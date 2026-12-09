#include "Panel.hpp"

namespace collab {

// ───────────────────────── Collab panel ─────────────────────────

CollabPopup* CollabPopup::create() {
    auto ret = new CollabPopup();
    if (ret->initAnchored(360.f, 340.f)) { ret->autorelease(); return ret; }
    delete ret;
    return nullptr;
}

bool CollabPopup::setup() {
    this->setTitle("Live Collab");
    m_content = CCNode::create();
    m_mainLayer->addChild(m_content);
    m_sig = Manager::get().signature();
    this->rebuild();
    this->schedule(schedule_selector(CollabPopup::poll), 0.4f);
    return true;
}

void CollabPopup::poll(float) {
    auto sig = Manager::get().signature();
    if (sig != m_sig) { m_sig = sig; this->rebuild(); }
}

void CollabPopup::rebuild() {
    if (m_codeInput) m_savedCode = m_codeInput->getString();
    m_codeInput = nullptr;
    m_statusLabel = nullptr;
    m_content->removeAllChildren();
    m_tagIds.clear();

    auto& m = Manager::get();
    auto sz = m_mainLayer->getContentSize();
    auto menu = CCMenu::create();
    menu->setPosition(ccp(0, 0));
    m_content->addChild(menu);

    auto label = [&](std::string const& text, float x, float y, float scale, ccColor3B col, bool left = false) {
        auto l = CCLabelBMFont::create(text.c_str(), "chatFont.fnt");
        l->setScale(scale);
        l->setColor(col);
        l->setAnchorPoint(left ? ccp(0, 0.5f) : ccp(0.5f, 0.5f));
        l->setPosition(ccp(x, y));
        m_content->addChild(l);
        return l;
    };
    auto button = [&](char const* text, float scale, CCPoint pos, SEL_MenuHandler h, int tag = 0) {
        auto item = CCMenuItemSpriteExtra::create(ButtonSprite::create(text), this, h);
        item->setScale(scale);
        item->m_baseScale = scale;
        item->setPosition(pos);
        item->setTag(tag);
        menu->addChild(item);
        return item;
    };
    auto tagFor = [&](std::string const& id) {
        m_tagIds.push_back(id);
        return static_cast<int>(m_tagIds.size()) - 1;
    };
    auto toggle = [&](char const* text, float y, bool on, int tag) {
        auto t = CCMenuItemToggler::createWithStandardSprites(this, menu_selector(CollabPopup::onToggle), 0.5f);
        t->setPosition(ccp(30.f, y));
        t->setTag(tag);
        t->toggle(on);
        menu->addChild(t);
        label(text, 48.f, y, 0.5f, {255, 255, 255}, true);
    };

    float cx = sz.width / 2;
    float y = sz.height - 50.f;
    ccColor3B white{255, 255, 255}, grey{170, 170, 170}, red{255, 110, 110}, gold{255, 215, 90};

    if (m.state == State::Idle) {
        label("Build a level together in real time.", cx, y, 0.6f, white);
        button("Host this level", 0.8f, ccp(cx, y - 40.f), menu_selector(CollabPopup::onHost));
        label("or join a friend with their invite code", cx, y - 85.f, 0.5f, grey);

        m_codeInput = TextInput::create(150.f, "Invite code");
        m_codeInput->setFilter("ABCDEFGHJKMNPQRSTUVWXYZabcdefghjkmnpqrstuvwxyz23456789");
        m_codeInput->setMaxCharCount(8);
        m_codeInput->setString(m_savedCode);
        m_codeInput->setPosition(ccp(cx - 45.f, y - 125.f));
        m_content->addChild(m_codeInput);
        button("Join", 0.7f, ccp(cx + 85.f, y - 125.f), menu_selector(CollabPopup::onJoin));

        label("Joining opens a NEW copy of the level.", cx, y - 170.f, 0.45f, gold);
        label("Save your current level first!", cx, y - 184.f, 0.45f, gold);
        m_statusLabel = label(m.status, cx, y - 215.f, 0.5f, red);
    }
    else if (m.state == State::Requesting || m.state == State::Syncing) {
        label(m.status.empty() ? "Working..." : m.status, cx, y - 40.f, 0.6f, white);
        button("Cancel", 0.7f, ccp(cx, y - 90.f), menu_selector(CollabPopup::onLeave));
    }
    else if (m.role == Role::Host) {
        label(fmt::format("Hosting  -  {} collaborator{}", m.peers.size(), m.peers.size() == 1 ? "" : "s"), cx, y, 0.6f, white);
        y -= 28.f;
        button("Copy Invite Code", 0.6f, ccp(cx - 62.f, y), menu_selector(CollabPopup::onCopy));
        button("New Code", 0.6f, ccp(cx + 75.f, y), menu_selector(CollabPopup::onRegen));
        label("The code is never shown, only copied.", cx, y - 20.f, 0.4f, grey);
        y -= 42.f;
        toggle("Lock joining", y, m.locked, 1);
        toggle("Guests can delete anyone's objects", y - 24.f, m.guestsDeleteAny, 2);
        y -= 56.f;

        // join requests
        if (!m.pending.empty()) {
            label("Join requests", 20.f, y, 0.5f, gold, true);
            y -= 22.f;
            int shown = 0;
            for (auto const& r : m.pending) {
                if (shown++ >= 3) { label(fmt::format("+{} more", m.pending.size() - 3), 20.f, y, 0.45f, grey, true); y -= 18.f; break; }
                label(clip(r.name, 18), 20.f, y, 0.5f, white, true);
                int tg = tagFor(r.rid);
                button("Accept", 0.4f, ccp(sz.width - 85.f, y), menu_selector(CollabPopup::onAccept), tg);
                button("Deny", 0.4f, ccp(sz.width - 38.f, y), menu_selector(CollabPopup::onDeny), tg);
                y -= 24.f;
            }
            y -= 6.f;
        }
        // players
        int shown = 0;
        for (auto const& [cid, p] : m.peers) {
            if (shown++ >= 5) { label(fmt::format("+{} more", m.peers.size() - 5), 20.f, y, 0.45f, grey, true); break; }
            label(clip(p.name, 18), 20.f, y, 0.5f, colorFor(p.col), true);
            int tg = tagFor(cid);
            button(p.canEdit ? "Can edit" : "View only", 0.4f, ccp(sz.width - 118.f, y), menu_selector(CollabPopup::onPerm), tg);
            button("Go to", 0.4f, ccp(sz.width - 68.f, y), menu_selector(CollabPopup::onGoto), tg);
            button("Kick", 0.4f, ccp(sz.width - 28.f, y), menu_selector(CollabPopup::onKick), tg);
            y -= 24.f;
        }
        button("End Session", 0.6f, ccp(cx, 26.f), menu_selector(CollabPopup::onLeave));
    }
    else { // guest
        label(fmt::format("Connected to {}", clip(m.hostName, 18)), cx, y, 0.6f, white);
        y -= 22.f;
        if (!m.canEdit) { label("The host set you to view-only", cx, y, 0.45f, gold); y -= 18.f; }
        y -= 10.f;
        label("In this session", 20.f, y, 0.5f, gold, true);
        y -= 22.f;
        int shown = 0;
        for (auto const& [cid, p] : m.peers) {
            if (shown++ >= 8) break;
            label(clip(p.name, 18) + (p.host ? "  (host)" : ""), 20.f, y, 0.5f, colorFor(p.col), true);
            button("Go to", 0.4f, ccp(sz.width - 36.f, y), menu_selector(CollabPopup::onGoto), tagFor(cid));
            y -= 24.f;
        }
        button("Leave", 0.6f, ccp(cx, 26.f), menu_selector(CollabPopup::onLeave));
    }
}

void CollabPopup::onHost(CCObject*) { Manager::get().host(); }

void CollabPopup::onJoin(CCObject*) {
    if (m_codeInput) m_savedCode = m_codeInput->getString();
    Manager::get().join(m_savedCode);
}

void CollabPopup::onLeave(CCObject*) { Manager::get().leave("Left the session"); }
void CollabPopup::onCopy(CCObject*) { Manager::get().copyInvite(); }
void CollabPopup::onRegen(CCObject*) {
    Manager::get().admin(matjson::makeObject({{"act", "regen"}}));
    Notification::create("New code generated. Copy it again to share.", NotificationIcon::Info, 1.8f)->show();
}

static std::string idFor(std::vector<std::string> const& ids, CCObject* s) {
    int t = static_cast<CCNode*>(s)->getTag();
    return (t >= 0 && t < static_cast<int>(ids.size())) ? ids[t] : "";
}

void CollabPopup::onAccept(CCObject* s) { Manager::get().admin(matjson::makeObject({{"act", "accept"}, {"rid", idFor(m_tagIds, s)}})); }
void CollabPopup::onDeny(CCObject* s)   { Manager::get().admin(matjson::makeObject({{"act", "deny"}, {"rid", idFor(m_tagIds, s)}})); }
void CollabPopup::onKick(CCObject* s)   { Manager::get().admin(matjson::makeObject({{"act", "kick"}, {"cid", idFor(m_tagIds, s)}})); }

void CollabPopup::onPerm(CCObject* s) {
    auto cid = idFor(m_tagIds, s);
    auto& m = Manager::get();
    if (auto it = m.peers.find(cid); it != m.peers.end())
        m.admin(matjson::makeObject({{"act", "perm"}, {"cid", cid}, {"edit", !it->second.canEdit}}));
}

void CollabPopup::onGoto(CCObject* s) {
    Manager::get().jumpTo(idFor(m_tagIds, s));
    this->onClose(nullptr);
}

void CollabPopup::onToggle(CCObject* s) {
    auto t = static_cast<CCMenuItemToggler*>(s);
    bool nowOn = !t->isToggled(); // callback fires before the visual flip
    Manager::get().admin(matjson::makeObject({{"act", "setting"}, {"k", t->getTag() == 1 ? "locked" : "gda"}, {"v", nowOn}}));
}

// ───────────────────────── Chat ─────────────────────────

ChatPopup* ChatPopup::create() {
    auto ret = new ChatPopup();
    if (ret->initAnchored(290.f, 110.f)) { ret->autorelease(); return ret; }
    delete ret;
    return nullptr;
}

bool ChatPopup::setup() {
    this->setTitle("Chat");
    auto sz = m_mainLayer->getContentSize();
    m_input = TextInput::create(200.f, "Message everyone...");
    m_input->setMaxCharCount(200);
    m_input->setPosition(ccp(sz.width / 2 - 32.f, sz.height / 2 - 12.f));
    m_mainLayer->addChild(m_input);

    auto menu = CCMenu::create();
    menu->setPosition(ccp(0, 0));
    m_mainLayer->addChild(menu);
    auto send = CCMenuItemSpriteExtra::create(ButtonSprite::create("Send"), this, menu_selector(ChatPopup::onSend));
    send->setScale(0.6f);
    send->m_baseScale = 0.6f;
    send->setPosition(ccp(sz.width - 42.f, sz.height / 2 - 12.f));
    menu->addChild(send);
    return true;
}

void ChatPopup::onSend(CCObject*) {
    auto text = m_input->getString();
    size_t a = text.find_first_not_of(" \t");
    if (a == std::string::npos) return;
    Manager::get().sendChat(text.substr(a));
    m_input->setString("");
}

}
