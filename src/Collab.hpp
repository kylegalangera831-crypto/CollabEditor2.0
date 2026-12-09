#pragma once
#include <Geode/Geode.hpp>
#include <matjson.hpp>
#include <deque>
#include <functional>
#include <map>
#include <unordered_map>

using namespace geode::prelude;

namespace collab {

    // Wire protocol version. Bump only for breaking changes. Unknown JSON fields and
    // unknown event types are ignored, so v1 / v2 / v3 clients can share a session.
    constexpr int PROTO = 1;

    enum class State { Idle, Requesting, Syncing, Active };
    enum class Role { None, Host, Guest };

    struct Peer {
        std::string cid, name;
        bool host = false, canEdit = true, hasPres = false, cursor = false;
        int col = 0;
        float cx = 0, cy = 0, x1 = 0, y1 = 0, x2 = 0, y2 = 0; // cursor + their screen rect (level units)
        double seen = 0;
    };
    struct JoinReq { std::string rid, name; };
    struct ChatLine { std::string who, text; int col; double time; bool system; };

    ccColor3B colorFor(int idx);
    double nowSec();
    std::string clip(std::string s, size_t maxBytes);

    class Overlay;
    class Hud;

    class Manager {
    public:
        static Manager& get();

        // ---- state read by the UI ----
        State state = State::Idle;
        Role role = Role::None;
        std::string status, myCid, myName, inviteCode, hostName;
        std::map<std::string, Peer> peers;
        std::vector<JoinReq> pending;
        std::deque<ChatLine> chat;
        bool guestsDeleteAny = true, locked = false, canEdit = true;
        LevelEditorLayer* lel = nullptr;
        EditorUI* ui = nullptr;

        bool isActive() const { return role != Role::None && state == State::Active; }
        std::string signature() const;

        // ---- actions ----
        void attach(EditorUI* ui, LevelEditorLayer* lel);
        void detach(LevelEditorLayer* lel);
        void host();
        void join(std::string code);
        void leave(std::string const& reason = "", bool notify = true);
        void admin(matjson::Value body);
        void sendChat(std::string const& text);
        void copyInvite();
        void jumpTo(std::string const& cid);

        // ---- hooks ----
        bool beforeRemove(GameObject* obj);
        void onTouch(CCTouch* touch);
        void flushSelected();
        void tick();

    private:
        using Reply = std::function<void(matjson::Value const&, std::string const&)>;
        void post(std::string const& path, matjson::Value body, Reply cb);
        void startTicker();
        void stopTicker();
        void pollJoin();
        void doSync();
        void handleSync(matjson::Value const& j);
        void applyEvent(matjson::Value const& e);
        void onSnapshot(matjson::Value const& m);
        void applySnapshot();
        void sendSnapshotTo(std::string const& cid);
        void baseline();
        void scanLocal(bool full);
        void addChat(std::string const& who, std::string const& text, int col, bool system);
        void resetSession();
        matjson::Value presence();
        GameObject* createRemote(std::string const& id, std::string const& str);
        void bind(std::string const& id, GameObject* obj);
        void unbind(std::string const& id);
        std::string newId();

        std::string sid, key, rid;
        int seq = 0, fails = 0, counter = 0, lastCount = -1, scanTick = 0, popsThisTick = 0;
        bool inFlight = false, firstSync = true, applyingRemote = false;
        bool snapApplied = true, awaitingAttach = false;
        double lastJoinPoll = 0, touchTime = 0;
        bool hasTouch = false;
        CCPoint touchPos;
        std::vector<matjson::Value> outbox;
        std::vector<matjson::Value> held;
        std::vector<std::string> snapIds;
        std::string snapStr, snapHdr;

        std::unordered_map<std::string, GameObject*> byId;
        std::unordered_map<GameObject*, std::string> ids;
        std::unordered_map<std::string, std::string> lastStr;

        Overlay* overlay = nullptr;
        Hud* hud = nullptr;
    };
}
