#pragma once
#include "Collab.hpp"
#include <map>

namespace collab {

    // Lives inside the editor's object layer so cursors/outlines move and zoom with the level.
    class Overlay : public CCNode {
    public:
        static Overlay* create(LevelEditorLayer* lel);
        ~Overlay() override;
        void popText(CCPoint pos, std::string const& text, int col);

    protected:
        bool init(LevelEditorLayer* lel);
        void update(float dt) override;
        float inv() const;

        struct Tags { CCLabelBMFont* name; CCLabelBMFont* cursor; };
        LevelEditorLayer* m_lel = nullptr;
        CCDrawNode* m_draw = nullptr;
        std::map<std::string, Tags> m_tags;
    };

    // Small HUD on the left edge: Collab button, Chat button, last few chat lines. Never covers the level.
    class Hud : public CCNode {
    public:
        static Hud* create();

    protected:
        bool init() override;
        void refresh(float dt);
        void onCollab(CCObject*);
        void onChat(CCObject*);

        CCMenuItemSpriteExtra* m_collabBtn = nullptr;
        CCMenuItemSpriteExtra* m_chatBtn = nullptr;
        CCLabelBMFont* m_badge = nullptr;
        std::vector<CCLabelBMFont*> m_lines;
    };
}
