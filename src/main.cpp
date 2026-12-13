#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <algorithm>

using namespace geode::prelude;

// AI Player v0.3.1
// Cube prototype: detect true Hazard objects and measure edge-to-edge distance.
class $modify(AIPlayerPlayLayer, PlayLayer) {
    struct Fields {
        bool enabled = false;
        bool jumpHeld = false;
        float cooldown = 0.f;
        float hudTimer = 0.f;
        float nearestGap = -1.f;
        unsigned int decisions = 0;
        Ref<CCMenu> menu;
        Ref<CCMenuItemLabel> toggle;
        Ref<CCLabelBMFont> status;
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

        auto status = CCLabelBMFont::create("CUBE | WAITING", "goldFont.fnt");
        status->setAnchorPoint({0.f, 0.5f});
        status->setPosition({12.f, 62.f});
        status->setScale(0.32f);
        status->setOpacity(220);
        this->addChild(status, 10000);

        m_fields->menu = menu;
        m_fields->toggle = item;
        m_fields->status = status;
        return true;
    }

    void toggleAI(CCObject*) {
        m_fields->enabled = !m_fields->enabled;
        if (!m_fields->enabled && m_fields->jumpHeld) {
            handleButton(false, 1, true);
            m_fields->jumpHeld = false;
        }
        updateToggleLabel();
        updateStatus();
        log::info("[AIPlayer] Play For Me: {}", m_fields->enabled ? "ON" : "OFF");
    }

    void updateToggleLabel() {
        if (!m_fields->toggle) return;
        auto children = m_fields->toggle->getChildren();
        if (!children || children->count() == 0) return;
        auto label = typeinfo_cast<CCLabelBMFont*>(children->objectAtIndex(0));
        if (label) label->setString(m_fields->enabled ? "AI: ON" : "AI: OFF");
    }

    void updateStatus() {
        if (!m_fields->status) return;
        if (!m_fields->enabled) {
            m_fields->status->setString("CUBE | WAITING");
        } else if (m_fields->nearestGap < 0.f) {
            m_fields->status->setString("CUBE | SCANNING");
        } else {
            auto msg = fmt::format("CUBE | GAP {:.0f} | DECISIONS {}",
                m_fields->nearestGap, m_fields->decisions);
            m_fields->status->setString(msg.c_str());
        }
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

        // First playable milestone is intentionally limited to Cube.
        if (player->m_isShip || player->m_isBall || player->m_isBird ||
            player->m_isDart || player->m_isRobot || player->m_isSpider ||
            player->m_isSwing) {
            if (m_fields->jumpHeld) {
                handleButton(false, 1, true);
                m_fields->jumpHeld = false;
            }
            if (m_fields->status) m_fields->status->setString("MODE NOT SUPPORTED");
            return;
        }

        m_fields->cooldown = std::max(0.f, m_fields->cooldown - dt);

        // Find the nearest real Hazard ahead. Type 0x2F is not assumed to be a hazard.
        float nearestGap = 100000.f;
        if (m_objects) {
            for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
                if (!object || object->m_isDisabled || !object->isVisible()) continue;
                if (static_cast<int>(object->m_objectType) != 2) continue;

                const auto hazardRect = object->getObjectRect();
                const auto playerRect = player->getObjectRect();
                const float gap = hazardRect.getMinX() - playerRect.getMaxX();

                if (gap >= -6.f && gap < nearestGap) nearestGap = gap;
            }
        }

        m_fields->nearestGap = nearestGap < 99999.f ? nearestGap : -1.f;

        // Distance is measured from the player's front edge to the hazard's near edge.
        const bool shouldJump =
            player->m_isOnGround &&
            nearestGap > 2.f &&
            nearestGap < 48.f &&
            m_fields->cooldown <= 0.f;

        if (shouldJump && !m_fields->jumpHeld) {
            handleButton(true, 1, true);
            m_fields->jumpHeld = true;
            m_fields->cooldown = 0.22f;
            ++m_fields->decisions;
            log::info("[AIPlayer][DECISION] Choice=JUMP gap={:.1f} decisions={}",
                nearestGap, m_fields->decisions);
        } else if (m_fields->jumpHeld) {
            handleButton(false, 1, true);
            m_fields->jumpHeld = false;
        }

        m_fields->hudTimer += dt;
        if (m_fields->hudTimer >= 0.12f) {
            m_fields->hudTimer = 0.f;
            updateStatus();
        }
    }

    void resetLevel() {
        if (m_fields->jumpHeld) {
            handleButton(false, 1, true);
            m_fields->jumpHeld = false;
        }
        m_fields->cooldown = 0.f;
        m_fields->nearestGap = -1.f;
        m_fields->decisions = 0;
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
    log::info("AI Player v0.3.1 loaded. Cube hazard sensing refined.");
}
