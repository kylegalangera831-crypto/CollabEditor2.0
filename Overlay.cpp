#include "Overlay.hpp"
#include "Panel.hpp"
#include <set>

namespace collab {

// ───────────────────────── Overlay (cursors, outlines, +/- popups) ─────────────────────────

Overlay* Overlay::create(LevelEditorLayer* lel) {
    auto ret = new Overlay();
    if (ret->init(lel)) { ret->autorelease(); return ret; }
    delete ret;
    return nullptr;
}

bool Overlay::init(LevelEditorLayer* lel) {
    if (!CCNode::init()) return false;
    m_lel = lel;
    m_draw = CCDrawNode::create();
    this->addChild(m_draw);
    this->scheduleUpdate();
    return true;
}

Overlay::~Overlay() {
    Manager::get().detach(m_lel); // editor closed -> end/leave the session
}

float Overlay::inv() const {
    auto p = this->getParent();
    float s = p ? p->getScale() : 1.f;
    return s > 0.001f ? 1.f / s : 1.f;
}

void Overlay::popText(CCPoint pos, std::string const& text, int col) {
    float k = inv();
    auto l = CCLabelBMFont::create(text.c_str(), "chatFont.fnt");
    l->setScale(0.6f * k);
    l->setColor(colorFor(col));
    l->setPosition(pos);
    this->addChild(l);
    l->runAction(CCSequence::create(
        CCSpawn::create(CCMoveBy::create(1.2f, ccp(0, 30.f * k)), CCFadeOut::create(1.2f), nullptr),
        CCRemoveSelf::create(), nullptr));
}

void Overlay::update(float) {
    m_draw->clear();
    auto& m = Manager::get();
    bool outlines = Mod::get()->getSettingValue<bool>("show-outlines");
    bool cursors = Mod::get()->getSettingValue<bool>("show-cursors");
    float k = inv();
    double t = nowSec();
    std::set<std::string> live;

    if (m.isActive()) {
        for (auto const& [cid, p] : m.peers) {
            if (!p.hasPres || t - p.seen > 6.0) continue;
            live.insert(cid);
            auto c3 = colorFor(p.col);
            ccColor4F line{c3.r / 255.f, c3.g / 255.f, c3.b / 255.f, 0.9f};
            ccColor4F fill{c3.r / 255.f, c3.g / 255.f, c3.b / 255.f, 0.04f};

            auto& tags = m_tags[cid];
            if (!tags.name) {
                tags.name = CCLabelBMFont::create(p.name.c_str(), "chatFont.fnt");
                tags.name->setAnchorPoint(ccp(0, 0));
                tags.name->setColor(c3);
                this->addChild(tags.name);
                tags.cursor = CCLabelBMFont::create("", "chatFont.fnt");
                tags.cursor->setAnchorPoint(ccp(0, 0));
                tags.cursor->setColor(c3);
                this->addChild(tags.cursor);
            }

            // their screen: outline + name tag
            tags.name->setVisible(outlines);
            if (outlines) {
                CCPoint v[4] = {ccp(p.x1, p.y1), ccp(p.x2, p.y1), ccp(p.x2, p.y2), ccp(p.x1, p.y2)};
                m_draw->drawPolygon(v, 4, fill, 2.f * k, line);
                tags.name->setString(p.name.c_str());
                tags.name->setScale(0.55f * k);
                tags.name->setPosition(ccp(p.x1 + 4 * k, p.y2 + 2 * k));
            }

            // their cursor: only while they are actually using one
            bool showCursor = cursors && p.cursor;
            tags.cursor->setVisible(showCursor);
            if (showCursor) {
                m_draw->drawDot(ccp(p.cx, p.cy), 6.f * k, ccc4f(0, 0, 0, 0.7f));
                m_draw->drawDot(ccp(p.cx, p.cy), 4.f * k, line);
                // e.g. "Spike  x:12 y:4"  (grid units; 1 block = 30 level units)
                tags.cursor->setString(fmt::format("{}  x:{} y:{}", p.name, static_cast<int>(p.cx / 30.f), static_cast<int>(p.cy / 30.f)).c_str());
                tags.cursor->setScale(0.5f * k);
                tags.cursor->setPosition(ccp(p.cx + 9 * k, p.cy + 5 * k));
            }
        }
    }

    for (auto it = m_tags.begin(); it != m_tags.end();) {
        if (!live.contains(it->first)) {
            if (it->second.name) it->second.name->removeFromParent();
            if (it->second.cursor) it->second.cursor->removeFromParent();
            it = m_tags.erase(it);
        } else ++it;
    }
}

// ───────────────────────── HUD ─────────────────────────

Hud* Hud::create() {
    auto ret = new Hud();
    if (ret->init()) { ret->autorelease(); return ret; }
    delete ret;
    return nullptr;
}

bool Hud::init() {
    if (!CCNode::init()) return false;
    auto win = CCDirector::get()->getWinSize();
    this->setPosition(ccp(6.f, win.height * 0.5f));

    auto menu = CCMenu::create();
    menu->setPosition(ccp(0, 0));
    this->addChild(menu);

    auto s1 = ButtonSprite::create("Collab");
    m_collabBtn = CCMenuItemSpriteExtra::create(s1, this, menu_selector(Hud::onCollab));
    m_collabBtn->setScale(0.45f);
    m_collabBtn->m_baseScale = 0.45f;
    m_collabBtn->setPosition(ccp(26.f, 0.f));
    menu->addChild(m_collabBtn);

    auto s2 = ButtonSprite::create("Chat");
    m_chatBtn = CCMenuItemSpriteExtra::create(s2, this, menu_selector(Hud::onChat));
    m_chatBtn->setScale(0.45f);
    m_chatBtn->m_baseScale = 0.45f;
    m_chatBtn->setPosition(ccp(26.f, -22.f));
    menu->addChild(m_chatBtn);

    m_badge = CCLabelBMFont::create("", "bigFont.fnt");
    m_badge->setScale(0.4f);
    m_badge->setColor({255, 220, 60});
    m_badge->setPosition(ccp(56.f, 6.f));
    this->addChild(m_badge);

    for (int i = 0; i < 4; i++) {
        auto l = CCLabelBMFont::create("", "chatFont.fnt");
        l->setAnchorPoint(ccp(0, 0.5f));
        l->setScale(0.5f);
        l->setPosition(ccp(4.f, 18.f + i * 11.f));
        l->setVisible(false);
        this->addChild(l);
        m_lines.push_back(l);
    }

    this->schedule(schedule_selector(Hud::refresh), 0.25f);
    this->refresh(0);
    return true;
}

void Hud::refresh(float) {
    auto& m = Manager::get();
    m_chatBtn->setVisible(m.isActive());
    int n = (m.role == Role::Host) ? static_cast<int>(m.pending.size()) : 0;
    m_badge->setString(n > 0 ? std::to_string(n).c_str() : "");

    double t = nowSec();
    for (size_t k = 0; k < m_lines.size(); k++) {
        auto l = m_lines[k];
        if (m.chat.size() > k) {
            auto const& c = m.chat[m.chat.size() - 1 - k];
            double age = t - c.time;
            if (age < 14.0) {
                l->setString(clip(c.system ? c.text : c.who + ": " + c.text, 60).c_str());
                l->setColor(c.system ? ccColor3B{200, 200, 200} : colorFor(c.col));
                l->setOpacity(age > 9.0 ? static_cast<GLubyte>(255 * (1.0 - (age - 9.0) / 5.0)) : 255);
                l->setVisible(true);
                continue;
            }
        }
        l->setVisible(false);
    }
}

void Hud::onCollab(CCObject*) { CollabPopup::create()->show(); }

void Hud::onChat(CCObject*) {
    if (Manager::get().isActive()) ChatPopup::create()->show();
}

}
