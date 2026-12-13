#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <algorithm>
#include <cmath>

using namespace geode::prelude;

// AI Player v0.3.0
// First playable prototype: autonomous Cube control using real level hazards.
class $modify(AIPlayerPlayLayer, PlayLayer) {
    struct Fields {
        bool enabled = false;
        bool jumpHeld = false;
        float cooldown = 0.f;
        unsigned int decisions = 0;
        Ref<CCMenu> menu;
        Ref<CCMenuItemLabel> toggle;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;

        auto label = CCLabelBMFont::create("AI: OFF", "bigFont.fnt");
        auto item = CCMenuItemLabel::create(
            label, this, menu_selector(AIPlayerPlayLayer::toggleAI)
        );
        auto menu = CCMenu::create(item, nullptr);
        menu->setPosition({0.f, 0.f});
        item->setPosition({58.f, 34.f});
        item->setScale(0.55f);
        this->addChild(menu, 10000);

        m_fields->menu = menu;
        m_fields->toggle = item;
        return true;
    }

    void toggleAI(CCObject*) {
        m_fields->enabled = !m_fields->enabled;
        if (!m_fields->enabled && m_fields->jumpHeld) {
            handleButton(false, 1, true);
            m_fields->jumpHeld = false;
        }
        updateToggleLabel();
        log::info("[AIPlayer] Play For Me: {}", m_fields->enabled ? "ON" : "OFF");
    }

    void updateToggleLabel() {
        if (!m_fields->toggle) return;
        auto label = typeinfo_cast<CCLabelBMFont*>(m_fields->toggle->getChildren()->objectAtIndex(0));
        if (label) label->setString(m_fields->enabled ? "AI: ON" : "AI: OFF");
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);

        auto player = m_player1;
        if (!player || player->m_isDead) {
            if (m_fields->jumpHeld) {
                handleButton(false, 1, true);
                m_fields->jumpHeld = false;
            }
            return;
        }

        if (!m_fields->enabled) return;

        // This first release only controls the Cube mode.
        if (player->m_isShip || player->m_isBall || player->m_isBird ||
            player->m_isDart || player->m_isRobot || player->m_isSpider ||
            player->m_isSwing) {
            if (m_fields->jumpHeld) {
                handleButton(false, 1, true);
                m_fields->jumpHeld = false;
            }
            return;
        }

        m_fields->cooldown = std::max(0.f, m_fields->cooldown - dt);

        // Find the nearest active hazard ahead of the player.
        float nearestGap = 100000.f;
        if (m_objects) {
            for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
                if (!object || object->m_isDisabled || !object->isVisible()) continue;

                const int type = static_cast<int>(object->m_objectType);
                if (type != 2 && type != 0x2F) continue;

                auto rect = object->getObjectRect();
                const float rightEdge = rect.getMaxX();
                const float gap = rightEdge - player->getPositionX();

                if (gap >= -8.f && gap < nearestGap) nearestGap = gap;
            }
        }

        // Cube jump decision: react to a hazard entering the short look-ahead zone.
        // A small cooldown prevents repeated taps while the same hazard is nearby.
        const bool shouldJump =
            player->m_isOnGround &&
            nearestGap > 2.f &&
            nearestGap < 42.f &&
            m_fields->cooldown <= 0.f;

        if (shouldJump && !m_fields->jumpHeld) {
            handleButton(true, 1, true);
            m_fields->jumpHeld = true;
            m_fields->cooldown = 0.22f;
            ++m_fields->decisions;
            log::info("[AIPlayer][DECISION] Choice=JUMP gap={:.1f} decisions={}",
                nearestGap, m_fields->decisions);
        }
        else if (m_fields->jumpHeld) {
            handleButton(false, 1, true);
            m_fields->jumpHeld = false;
        }
    }

    void resetLevel() {
        if (m_fields->jumpHeld) {
            handleButton(false, 1, true);
            m_fields->jumpHeld = false;
        }
        m_fields->cooldown = 0.f;
        PlayLayer::resetLevel();
    }

    void onQuit() {
        if (m_fields->jumpHeld) {
            handleButton(false, 1, true);
            m_fields->jumpHeld = false;
        }
        PlayLayer::onQuit();
    }
};

$on_mod(Loaded) {
    log::info("AI Player v0.3.0 loaded. Cube autonomous control is ready.");
}
