#include "Collab.hpp"
#include "Overlay.hpp"
#include <Geode/utils/web.hpp>
#include <Geode/utils/general.hpp>
#include <chrono>
#include <set>
#include <unordered_set>

namespace collab {

double nowSec() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

ccColor3B colorFor(int i) {
    static const ccColor3B P[8] = {
        {255, 95, 95}, {95, 170, 255}, {110, 230, 120}, {255, 205, 70},
        {200, 120, 255}, {255, 140, 200}, {90, 235, 225}, {255, 150, 70}
    };
    return P[((i % 8) + 8) % 8];
}

std::string clip(std::string s, size_t maxBytes) {
    if (s.size() <= maxBytes) return s;
    size_t n = maxBytes;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) n--; // don't cut a UTF-8 char
    return s.substr(0, n) + "...";
}

namespace {
    class Ticker : public CCObject {
    public:
        void tick(float) { Manager::get().tick(); }
    };
    Ticker* g_ticker = nullptr;

    std::string S(matjson::Value const& v, char const* k, std::string d = "") { return v[k].asString().unwrapOr(d); }
    int I(matjson::Value const& v, char const* k, int d = 0) { return static_cast<int>(v[k].asInt().unwrapOr(d)); }
    bool B(matjson::Value const& v, char const* k, bool d = false) { return v[k].asBool().unwrapOr(d); }
    float D(matjson::Value const& v, char const* k, float d = 0.f) { return static_cast<float>(v[k].asDouble().unwrapOr(d)); }

    // Normalise an object save string to exactly one trailing ';'
    std::string norm(std::string s) {
        while (!s.empty() && (s.back() == ';' || s.back() == '\n')) s.pop_back();
        s.push_back(';');
        return s;
    }
    int objectIdOf(std::string const& s) {
        if (s.rfind("1,", 0) != 0) return -1;
        return std::atoi(s.c_str() + 2);
    }
    // GD-version safety: an object ID that doesn't exist in THIS GD version is skipped, not crashed on.
    // (If your bindings return gd::string here, change to `!f.empty()`.)
    bool knownObject(int id) {
        if (id <= 0) return false;
        auto f = ObjectToolbox::sharedState()->intKeyToFrame(id);
        return f && *f;
    }
    std::string ownerOf(std::string const& id) {
        auto p = id.find('-');
        return p == std::string::npos ? "" : id.substr(0, p);
    }
    std::string baseUrl() {
        auto u = Mod::get()->getSettingValue<std::string>("server-url");
        while (!u.empty() && u.back() == '/') u.pop_back();
        return u;
    }
    std::string displayName() {
        auto n = Mod::get()->getSettingValue<std::string>("display-name");
        if (n.empty()) n = std::string(GJAccountManager::get()->m_username);
        if (n.empty()) n = "Player";
        return clip(n, 20);
    }
    std::string normSave(GameObject* o, LevelEditorLayer* lel) {
        return norm(std::string(o->getSaveString(lel)));
    }
}

Manager& Manager::get() {
    static Manager m;
    return m;
}

// ───────────────────────── networking ─────────────────────────

void Manager::post(std::string const& path, matjson::Value body, Reply cb) {
    web::WebRequest req;
    req.timeout(std::chrono::seconds(12));
    req.header("Content-Type", "application/json");
    req.bodyJSON(body);

    auto* l = new EventListener<web::WebTask>();
    l->bind([cb, l](web::WebTask::Event* e) {
        if (auto* res = e->getValue()) {
            std::string err;
            matjson::Value out;
            if (!res->ok()) {
                err = fmt::format("Can't reach relay server (HTTP {})", res->code());
            } else if (auto j = res->json()) {
                out = j.unwrap();
                if (out.isObject() && out.contains("error")) err = out["error"].asString().unwrapOr("Server error");
            } else {
                err = "Bad response from relay server";
            }
            cb(out, err);
            Loader::get()->queueInMainThread([l] { delete l; });
        } else if (e->isCancelled()) {
            cb(matjson::Value(), "Request cancelled");
            Loader::get()->queueInMainThread([l] { delete l; });
        }
    });
    l->setFilter(req.post(baseUrl() + path));
}

void Manager::startTicker() {
    if (!g_ticker) g_ticker = new Ticker();
    float iv = static_cast<float>(Mod::get()->getSettingValue<double>("sync-interval"));
    if (iv < 0.05f) iv = 0.05f;
    CCDirector::get()->getScheduler()->scheduleSelector(schedule_selector(Ticker::tick), g_ticker, iv, false);
}

void Manager::stopTicker() {
    if (g_ticker) CCDirector::get()->getScheduler()->unscheduleSelector(schedule_selector(Ticker::tick), g_ticker);
}

// ───────────────────────── session lifecycle ─────────────────────────

void Manager::resetSession() {
    role = Role::None;
    state = State::Idle;
    sid.clear(); key.clear(); rid.clear(); myCid.clear(); inviteCode.clear(); hostName.clear();
    peers.clear(); pending.clear(); outbox.clear(); held.clear();
    snapIds.clear(); snapStr.clear(); snapHdr.clear();
    byId.clear(); ids.clear(); lastStr.clear();
    seq = 0; fails = 0; counter = 0; lastCount = -1; scanTick = 0;
    inFlight = false; firstSync = true; applyingRemote = false;
    snapApplied = true; awaitingAttach = false;
    guestsDeleteAny = true; locked = false; canEdit = true;
}

void Manager::leave(std::string const& reason, bool notify) {
    if (role != Role::None && !sid.empty()) {
        post("/v1/leave", matjson::makeObject({{"sid", sid}, {"cid", myCid}, {"key", key}}),
             [](matjson::Value const&, std::string const&) {});
    }
    stopTicker();
    resetSession();
    status = reason;
    if (notify && !reason.empty()) Notification::create(reason, NotificationIcon::Info, 2.5f)->show();
}

void Manager::host() {
    if (state != State::Idle) return;
    if (!lel) { status = "Open a level in the editor first"; return; }
    myName = displayName();
    state = State::Requesting;
    status = "Creating session...";
    post("/v1/create", matjson::makeObject({
        {"name", myName}, {"proto", PROTO},
        {"gd", std::string(GEODE_GD_VERSION_STRING)}, {"platform", std::string(GEODE_PLATFORM_NAME)}
    }), [this](matjson::Value const& j, std::string const& err) {
        if (!err.empty()) { state = State::Idle; status = err; return; }
        sid = S(j, "sid"); myCid = S(j, "cid"); key = S(j, "key"); inviteCode = S(j, "code");
        role = Role::Host; state = State::Active; snapApplied = true; canEdit = true;
        hostName = myName;
        baseline();
        status = "Hosting";
        addChat("", "Session started. Use Collab > Copy Invite Code to share it.", 0, true);
        startTicker();
    });
}

void Manager::join(std::string code) {
    if (state != State::Idle) return;
    std::string c;
    for (char ch : code) if (std::isalnum(static_cast<unsigned char>(ch))) c.push_back(static_cast<char>(std::toupper(ch)));
    if (c.empty()) { status = "Enter an invite code"; return; }
    myName = displayName();
    state = State::Requesting;
    status = "Contacting server...";
    post("/v1/join", matjson::makeObject({
        {"code", c}, {"name", myName}, {"proto", PROTO},
        {"gd", std::string(GEODE_GD_VERSION_STRING)}, {"platform", std::string(GEODE_PLATFORM_NAME)}
    }), [this](matjson::Value const& j, std::string const& err) {
        if (state != State::Requesting) return;
        if (!err.empty()) { state = State::Idle; status = err; return; }
        rid = S(j, "rid");
        status = "Waiting for the host to accept...";
        lastJoinPoll = 0;
        startTicker();
    });
}

void Manager::pollJoin() {
    if (inFlight || rid.empty()) return;
    if (nowSec() - lastJoinPoll < 1.0) return;
    lastJoinPoll = nowSec();
    inFlight = true;
    post("/v1/joinstatus", matjson::makeObject({{"rid", rid}}), [this](matjson::Value const& j, std::string const& err) {
        inFlight = false;
        if (state != State::Requesting) return;
        if (!err.empty()) {
            if (++fails > 6) { stopTicker(); resetSession(); status = err; }
            return;
        }
        fails = 0;
        auto st = S(j, "status");
        if (st == "denied") { stopTicker(); resetSession(); status = "The host denied your request"; }
        else if (st == "expired") { stopTicker(); resetSession(); status = "Request expired"; }
        else if (st == "accepted") {
            sid = S(j, "sid"); myCid = S(j, "cid"); key = S(j, "key"); hostName = S(j, "host", "Host");
            seq = I(j, "seq");
            role = Role::Guest; state = State::Syncing; snapApplied = false; canEdit = true;
            status = "Receiving level...";
        }
    });
}

void Manager::admin(matjson::Value body) {
    if (role != Role::Host) return;
    body["sid"] = sid; body["cid"] = myCid; body["key"] = key;
    post("/v1/admin", body, [this](matjson::Value const&, std::string const& err) {
        if (!err.empty()) status = err;
    });
}

void Manager::copyInvite() {
    if (role != Role::Host || inviteCode.empty()) return;
    utils::clipboard::write(inviteCode);   // code is never displayed, only copied
    Notification::create("Invite code copied", NotificationIcon::Success, 1.5f)->show();
}

void Manager::sendChat(std::string const& text) {
    if (!isActive() || text.empty()) return;
    auto t = clip(text, 200);
    outbox.push_back(matjson::makeObject({{"t", "chat"}, {"m", t}}));
    int col = 0;
    addChat(myName, t, role == Role::Host ? 0 : 1, false);
}

void Manager::addChat(std::string const& who, std::string const& text, int col, bool system) {
    chat.push_back({who, text, col, nowSec(), system});
    while (chat.size() > 100) chat.pop_front();
}

void Manager::jumpTo(std::string const& cid) {
    if (!lel) return;
    auto it = peers.find(cid);
    if (it == peers.end() || !it->second.hasPres) return;
    auto& p = it->second;
    auto layer = lel->m_objectLayer;
    auto win = CCDirector::get()->getWinSize();
    float s = layer->getScale();
    layer->setPosition(ccp(win.width / 2 - (p.x1 + p.x2) / 2 * s, win.height / 2 - (p.y1 + p.y2) / 2 * s));
}

std::string Manager::signature() const {
    std::string s = fmt::format("{}|{}|{}|{}|{}|{}", static_cast<int>(role), static_cast<int>(state), status, guestsDeleteAny, locked, canEdit);
    for (auto const& [cid, p] : peers) s += fmt::format("|{}:{}:{}", cid, p.canEdit, p.name);
    for (auto const& r : pending) s += "|r" + r.rid;
    return s;
}

// ───────────────────────── editor binding ─────────────────────────

void Manager::attach(EditorUI* u, LevelEditorLayer* l) {
    ui = u; lel = l;
    byId.clear(); ids.clear(); lastStr.clear(); lastCount = -1;
    overlay = Overlay::create(l);
    l->m_objectLayer->addChild(overlay, 10000);
    hud = Hud::create();
    u->addChild(hud, 500);
    if (awaitingAttach) applySnapshot();
}

void Manager::detach(LevelEditorLayer* l) {
    if (lel != l) return; // an old editor being freed after we already opened the new one
    lel = nullptr; ui = nullptr; overlay = nullptr; hud = nullptr;
    byId.clear(); ids.clear(); lastStr.clear();
    if (role == Role::Host || (role == Role::Guest && state == State::Active)) leave("", false);
}

void Manager::onTouch(CCTouch* t) {
    if (!lel || !isActive()) return;
    touchPos = lel->m_objectLayer->convertToNodeSpace(t->getLocation());
    touchTime = nowSec();
    hasTouch = true;
}

// ───────────────────────── object tracking ─────────────────────────

std::string Manager::newId() { return myCid + "-" + std::to_string(++counter); }

void Manager::bind(std::string const& id, GameObject* obj) {
    byId[id] = obj;
    ids[obj] = id;
    lastStr[id] = normSave(obj, lel);
}

void Manager::unbind(std::string const& id) {
    auto it = byId.find(id);
    if (it != byId.end()) { ids.erase(it->second); byId.erase(it); }
    lastStr.erase(id);
}

// Give every object that already exists an id WITHOUT announcing it (it goes out in the snapshot).
void Manager::baseline() {
    if (!lel) return;
    for (auto obj : CCArrayExt<GameObject*>(lel->m_objects)) {
        if (!ids.contains(obj)) bind(newId(), obj);
    }
    lastCount = lel->m_objects->count();
}

void Manager::scanLocal(bool full) {
    if (!lel || !ui || !snapApplied || applyingRemote) return;
    int count = lel->m_objects->count();

    if (count != lastCount || full) {
        lastCount = count;
        std::unordered_set<GameObject*> current;
        if (full) {
            for (auto obj : CCArrayExt<GameObject*>(lel->m_objects)) current.insert(obj);
            // objects that vanished without going through removeObject (undo, etc.)
            std::vector<std::string> gone;
            for (auto const& [obj, id] : ids) if (!current.contains(obj)) gone.push_back(id);
            for (auto const& id : gone) {
                outbox.push_back(matjson::makeObject({{"t", "del"}, {"id", id}}));
                unbind(id);
            }
        }
        std::vector<GameObject*> fresh;
        for (auto obj : CCArrayExt<GameObject*>(lel->m_objects)) if (!ids.contains(obj)) fresh.push_back(obj);
        for (auto obj : fresh) {
            if (role == Role::Guest && !canEdit) {          // view-only: take it back out
                applyingRemote = true; lel->removeObject(obj, true); applyingRemote = false;
                continue;
            }
            auto id = newId();
            bind(id, obj);
            outbox.push_back(matjson::makeObject({{"t", "place"}, {"id", id}, {"s", lastStr[id]}}));
        }
        if (!fresh.empty()) lastCount = lel->m_objects->count();
    }
    flushSelected();
}

// Send updates for selected objects whose save string changed (move / rotate / scale / edit).
void Manager::flushSelected() {
    if (!lel || !ui || !isActive() || !snapApplied || applyingRemote) return;
    auto sel = ui->getSelectedObjects();
    if (!sel) return;
    for (auto obj : CCArrayExt<GameObject*>(sel)) {
        auto it = ids.find(obj);
        if (it == ids.end()) continue;
        auto s = normSave(obj, lel);
        if (lastStr[it->second] != s) {
            if (role == Role::Guest && !canEdit) continue;
            lastStr[it->second] = s;
            outbox.push_back(matjson::makeObject({{"t", "upd"}, {"id", it->second}, {"s", s}}));
        }
    }
}

// Called by the removeObject hook. Return false to cancel the deletion.
bool Manager::beforeRemove(GameObject* o) {
    if (applyingRemote || !isActive() || !o) return true;
    auto it = ids.find(o);
    if (it == ids.end()) return true;
    auto id = it->second;
    if (role == Role::Guest) {
        bool mine = ownerOf(id) == myCid;
        if (!canEdit || (!mine && !guestsDeleteAny)) {
            Notification::create("You can't delete that object", NotificationIcon::Error, 1.2f)->show();
            return false;
        }
    }
    outbox.push_back(matjson::makeObject({{"t", "del"}, {"id", id}}));
    unbind(id);
    return true;
}

GameObject* Manager::createRemote(std::string const& id, std::string const& str) {
    if (!lel) return nullptr;
    if (!knownObject(objectIdOf(str))) return nullptr; // newer-GD object on an older GD: skip safely
    applyingRemote = true;
    auto arr = lel->createObjectsFromString(str, true, true);
    applyingRemote = false;
    GameObject* obj = (arr && arr->count() > 0) ? static_cast<GameObject*>(arr->objectAtIndex(0)) : nullptr;
    if (obj) bind(id, obj);
    lastCount = lel->m_objects->count();
    return obj;
}

// ───────────────────────── presence ─────────────────────────

matjson::Value Manager::presence() {
    auto layer = lel->m_objectLayer;
    auto win = CCDirector::get()->getWinSize();
    auto a = layer->convertToNodeSpace(ccp(0, 0));
    auto b = layer->convertToNodeSpace(ccp(win.width, win.height));
    bool active = hasTouch && nowSec() - touchTime < 2.0;   // cursor only shows while input is detected
    CCPoint c = active ? touchPos : ccp((a.x + b.x) / 2, (a.y + b.y) / 2);
    return matjson::makeObject({
        {"a", active}, {"x", c.x}, {"y", c.y},
        {"x1", a.x}, {"y1", a.y}, {"x2", b.x}, {"y2", b.y}
    });
}

// ───────────────────────── sync loop ─────────────────────────

void Manager::tick() {
    popsThisTick = 0;
    if (state == State::Requesting && role == Role::None) { pollJoin(); return; }
    if (role == Role::None) return;
    if (lel && state == State::Active) scanLocal(++scanTick % 15 == 0);
    doSync();
}

void Manager::doSync() {
    if (inFlight) return;
    inFlight = true;

    auto out = std::move(outbox);
    outbox.clear();
    matjson::Value arr = matjson::Value::array();
    for (auto const& o : out) arr.push(o);

    auto body = matjson::makeObject({{"sid", sid}, {"cid", myCid}, {"key", key}, {"since", seq}});
    body["out"] = arr;
    if (lel && state == State::Active) body["pres"] = presence();

    post("/v1/sync", body, [this, out](matjson::Value const& j, std::string const& err) {
        inFlight = false;
        if (role == Role::None) return;
        if (!err.empty()) {
            if (err == "kicked") { leave("You were removed from the session"); return; }
            if (err == "closed") { leave("The host ended the session"); return; }
            outbox.insert(outbox.begin(), out.begin(), out.end()); // retry; ops are idempotent
            if (++fails >= 20) leave("Lost connection to the relay server");
            return;
        }
        fails = 0;
        handleSync(j);
    });
}

void Manager::handleSync(matjson::Value const& j) {
    if (B(j, "gap")) { leave("Out of sync - please rejoin"); return; }
    seq = I(j, "seq", seq);
    guestsDeleteAny = B(j["set"], "gda", true);
    locked = B(j["set"], "locked", false);
    canEdit = B(j["you"], "edit", true);

    // roster
    std::set<std::string> seen;
    if (auto a = j["players"].asArray()) {
        for (auto const& pj : a.unwrap()) {
            auto cid = S(pj, "cid");
            if (cid.empty() || cid == myCid) continue;
            seen.insert(cid);
            auto& p = peers[cid];
            bool isNew = p.cid.empty();
            p.cid = cid; p.name = S(pj, "name", "?"); p.col = I(pj, "col"); p.host = B(pj, "host"); p.canEdit = B(pj, "edit", true);
            auto const& pr = pj["pres"];
            if (pr.isObject()) {
                p.hasPres = true; p.seen = nowSec();
                p.cursor = B(pr, "a"); p.cx = D(pr, "x"); p.cy = D(pr, "y");
                p.x1 = D(pr, "x1"); p.y1 = D(pr, "y1"); p.x2 = D(pr, "x2"); p.y2 = D(pr, "y2");
            } else p.hasPres = false;
            if (isNew && !firstSync) addChat("", p.name + " joined", p.col, true);
        }
    }
    for (auto it = peers.begin(); it != peers.end();) {
        if (!seen.contains(it->first)) { addChat("", it->second.name + " left", it->second.col, true); it = peers.erase(it); }
        else ++it;
    }
    firstSync = false;

    // host-only: join requests + people who need a snapshot
    if (role == Role::Host) {
        pending.clear();
        if (auto a = j["pending"].asArray()) for (auto const& r : a.unwrap()) pending.push_back({S(r, "rid"), S(r, "name", "?")});
        if (auto a = j["snapFor"].asArray()) for (auto const& c : a.unwrap()) sendSnapshotTo(c.asString().unwrapOr(""));
    }
    // guest-only: private mail (the snapshot)
    if (role == Role::Guest) {
        if (auto a = j["mail"].asArray()) for (auto const& m : a.unwrap()) if (S(m, "t") == "snap") onSnapshot(m);
    }
    // object events
    if (auto a = j["events"].asArray()) {
        for (auto const& e : a.unwrap()) {
            if (S(e, "t") != "chat" && !snapApplied) held.push_back(e);
            else applyEvent(e);
        }
    }
}

void Manager::applyEvent(matjson::Value const& e) {
    auto t = S(e, "t");
    if (t == "chat") { addChat(S(e, "n"), S(e, "m"), I(e, "col"), false); return; }
    if (!lel || !ui) return; // unknown event types fall through harmlessly (forward compatibility)

    auto id = S(e, "id");
    if (id.empty()) return;
    auto who = S(e, "c");
    std::string name = "?"; int col = 0;
    if (auto it = peers.find(who); it != peers.end()) { name = it->second.name; col = it->second.col; }
    bool pops = Mod::get()->getSettingValue<bool>("show-popups") && overlay && popsThisTick < 4;

    if (t == "place") {
        if (byId.contains(id)) return;                      // idempotent
        if (auto obj = createRemote(id, S(e, "s")); obj && pops) { popsThisTick++; overlay->popText(obj->getPosition(), "+ " + name, col); }
    } else if (t == "upd") {
        auto it = byId.find(id);
        if (it != byId.end()) {
            auto old = it->second;
            unbind(id);
            applyingRemote = true;
            ui->deselectObject(old);
            lel->removeObject(old, true);
            applyingRemote = false;
        }
        createRemote(id, S(e, "s"));
    } else if (t == "del") {
        auto it = byId.find(id);
        if (it == byId.end()) return;
        auto obj = it->second;
        auto pos = obj->getPosition();
        unbind(id);
        applyingRemote = true;
        ui->deselectObject(obj);
        lel->removeObject(obj, true);
        applyingRemote = false;
        lastCount = lel->m_objects->count();
        if (pops) { popsThisTick++; overlay->popText(pos, "- " + name, col); }
    }
}

// ───────────────────────── snapshots (late join) ─────────────────────────

void Manager::sendSnapshotTo(std::string const& cid) {
    if (cid.empty() || !lel) return;
    scanLocal(true); // make sure everything is announced/ID'd first
    matjson::Value idArr = matjson::Value::array();
    std::string all;
    for (auto obj : CCArrayExt<GameObject*>(lel->m_objects)) {
        auto it = ids.find(obj);
        if (it == ids.end()) continue;
        idArr.push(it->second);
        all += norm(std::string(obj->getSaveString(lel)));
    }
    // level settings header (colors, speed, ...) = first ';' segment of the level string
    std::string full = std::string(lel->getLevelString());
    std::string hdr = full.substr(0, full.find(';'));
    outbox.push_back(matjson::makeObject({{"t", "snap"}, {"to", cid}, {"s", all}, {"hdr", hdr}}));
    outbox.back()["ids"] = idArr;
}

void Manager::onSnapshot(matjson::Value const& m) {
    if (role != Role::Guest || snapApplied || awaitingAttach) return;
    snapIds.clear();
    if (auto a = m["ids"].asArray()) for (auto const& v : a.unwrap()) snapIds.push_back(v.asString().unwrapOr(""));
    snapStr = S(m, "s");
    snapHdr = S(m, "hdr");
    awaitingAttach = true;
    status = "Opening editor...";

    // Joining always opens a NEW local copy so your own levels are never touched.
    auto level = GJGameLevel::create();
    level->m_levelName = "Collab - " + hostName;
    level->m_levelType = GJLevelType::Editor;
    if (!snapHdr.empty()) level->m_levelString = ZipUtils::compressString(snapHdr + ";", false, 0);
    LocalLevelManager::sharedState()->m_localLevels->insertObject(level, 0);
    CCDirector::get()->replaceScene(CCTransitionFade::create(0.4f, LevelEditorLayer::scene(level, false)));
}

void Manager::applySnapshot() {
    awaitingAttach = false;
    if (!lel) return;
    applyingRemote = true;
    auto arr = snapStr.empty() ? nullptr : lel->createObjectsFromString(snapStr, true, true);
    applyingRemote = false;
    if (arr) {
        size_t n = std::min<size_t>(arr->count(), snapIds.size());
        for (size_t i = 0; i < n; i++) bind(snapIds[i], static_cast<GameObject*>(arr->objectAtIndex(i)));
    }
    lastCount = lel->m_objects->count();
    snapApplied = true;
    state = State::Active;
    status = "Connected";
    addChat("", "Joined " + hostName + "'s session", 0, true);
    auto pendingEvents = std::move(held);
    held.clear();
    for (auto const& e : pendingEvents) applyEvent(e);
    snapStr.clear(); snapIds.clear();
}

} // namespace collab
