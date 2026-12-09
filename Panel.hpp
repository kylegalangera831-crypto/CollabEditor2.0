#pragma once
#include "Collab.hpp"
#include <Geode/ui/TextInput.hpp>

namespace collab {

    // Host / Join / manage players. Rebuilds itself only when the session state changes.
    class CollabPopup : public Popup<> {
    public:
        static CollabPopup* create();

    protected:
        bool setup() override;
        void rebuild();
        void poll(float dt);

        void onHost(CCObject*);
        void onJoin(CCObject*);
        void onLeave(CCObject*);
        void onCopy(CCObject*);
        void onRegen(CCObject*);
        void onAccept(CCObject*);
        void onDeny(CCObject*);
        void onKick(CCObject*);
        void onPerm(CCObject*);
        void onGoto(CCObject*);
        void onToggle(CCObject*);

        CCNode* m_content = nullptr;
        CCLabelBMFont* m_statusLabel = nullptr;
        TextInput* m_codeInput = nullptr;
        std::string m_sig, m_savedCode;
        std::vector<std::string> m_tagIds; // button tag -> request id / player id
    };

    // Tiny chat box (a popup so editor hotkeys don't fire while typing).
    class ChatPopup : public Popup<> {
    public:
        static ChatPopup* create();

    protected:
        bool setup() override;
        void onSend(CCObject*);
        TextInput* m_input = nullptr;
    };
}
