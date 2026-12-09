#include "Collab.hpp"
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/LevelEditorLayer.hpp>

// Entry point: these hooks connect the editor to the collab Manager.
// All the real logic lives in Collab.cpp / Overlay.cpp / Panel.cpp.

class $modify(CollabEditorUI, EditorUI) {
    bool init(LevelEditorLayer* lel) {
        if (!EditorUI::init(lel)) return false;
        collab::Manager::get().attach(this, lel);   // adds the HUD + cursor overlay
        return true;
    }

    // Touch / mouse-click positions drive the shared cursor.
    bool ccTouchBegan(CCTouch* t, CCEvent* e) {
        bool r = EditorUI::ccTouchBegan(t, e);
        collab::Manager::get().onTouch(t);
        return r;
    }
    void ccTouchMoved(CCTouch* t, CCEvent* e) {
        EditorUI::ccTouchMoved(t, e);
        collab::Manager::get().onTouch(t);
    }

    // Make sure the last edit to a selected object is sent before it gets deselected.
    void deselectAll() {
        collab::Manager::get().flushSelected();
        EditorUI::deselectAll();
    }
};

class $modify(CollabLevelEditorLayer, LevelEditorLayer) {
    // Every deletion goes through here: lets us sync it, or block it if the host disallows it.
    void removeObject(GameObject* obj, bool idk) {
        if (!collab::Manager::get().beforeRemove(obj)) return;
        LevelEditorLayer::removeObject(obj, idk);
    }
};
