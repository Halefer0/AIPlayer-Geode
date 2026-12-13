#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <algorithm>
#include <string>

using namespace geode::prelude;

// AI Player v0.5.0
// Independent PlayerObject companion + geometry-aware Cube jump timing.
class $modify(AIPlayerPlayLayer, PlayLayer) {
    struct Fields {
        bool playForMe = false;
        bool playWithMe = false;
        bool jumpHeld = false;
        float hudTimer = 0.f;
        float nearestGap = -1.f;
        unsigned int decisions = 0;
        GameObject* lastJumpHazard = nullptr;
        GameObject* companionLastHazard = nullptr;
        Ref<CCMenu> menu;
        Ref<CCMenuItemLabel> playForMeButton;
        Ref<CCMenuItemLabel> playWithMeButton;
        Ref<CCLabelBMFont> status;
        Ref<PlayerObject> companion;
        float companionJumpTime = 0.f;
        float companionJumpDuration = 0.48f;
        float companionJumpHeight = 54.f;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;

        auto forMe = CCMenuItemLabel::create(
            CCLabelBMFont::create("FOR: OFF", "bigFont.fnt"),
            this, menu_selector(AIPlayerPlayLayer::togglePlayForMe)
        );
        auto withMe = CCMenuItemLabel::create(
            CCLabelBMFont::create("WITH: OFF", "bigFont.fnt"),
            this, menu_selector(AIPlayerPlayLayer::togglePlayWithMe)
        );

        auto menu = CCMenu::create(forMe, withMe, nullptr);
        menu->setPosition({0.f, 0.f});
        forMe->setPosition({68.f, 34.f});
        forMe->setScale(0.40f);
        withMe->setPosition({190.f, 34.f});
        withMe->setScale(0.40f);
        this->addChild(menu, 10000);

        auto status = CCLabelBMFont::create("AI | READY", "goldFont.fnt");
        status->setAnchorPoint({0.f, 0.5f});
        status->setPosition({12.f, 65.f});
        status->setScale(0.27f);
        status->setOpacity(220);
        this->addChild(status, 10000);

        m_fields->menu = menu;
        m_fields->playForMeButton = forMe;
        m_fields->playWithMeButton = withMe;
        m_fields->status = status;
        return true;
    }

    void setButtonText(CCMenuItemLabel* button, const char* value) {
        if (!button) return;
        auto children = button->getChildren();
        if (!children || children->count() == 0) return;
        auto label = typeinfo_cast<CCLabelBMFont*>(children->objectAtIndex(0));
        if (label) label->setString(value);
    }

    void togglePlayForMe(CCObject*) {
        m_fields->playForMe = !m_fields->playForMe;
        if (m_fields->playForMe) {
            m_fields->playWithMe = false;
            removeCompanion();
        }
        releaseJump();
        updateModeUI();
    }

    void togglePlayWithMe(CCObject*) {
        m_fields->playWithMe = !m_fields->playWithMe;
        if (m_fields->playWithMe) {
            m_fields->playForMe = false;
            releaseJump();
            createCompanion();
        } else {
            removeCompanion();
        }
        updateModeUI();
    }

    void releaseJump() {
        if (m_fields->jumpHeld) {
            handleButton(false, 1, true);
            m_fields->jumpHeld = false;
        }
    }

    void createCompanion() {
        if (m_fields->companion || !m_objectLayer) return;

        // This is a separate Geometry Dash PlayerObject, not a copied CCSprite.
        // It has its own position, jump timer and hazard target.
        auto companion = PlayerObject::create(1, 1, this, m_objectLayer, true);
        if (!companion) {
            log::error("[AIPlayer] Could not create companion PlayerObject");
            return;
        }
        companion->setOpacity(230);
        companion->setColor({100, 220, 255});
        companion->setScale(0.82f);
        m_objectLayer->addChild(companion, 100);
        m_fields->companion = companion;
        m_fields->companionJumpTime = 0.f;
        m_fields->companionLastHazard = nullptr;
        log::info("[AIPlayer] Independent companion PlayerObject created");
    }

    void removeCompanion() {
        if (m_fields->companion) {
            m_fields->companion->removeFromParentAndCleanup(true);
            m_fields->companion = nullptr;
        }
        m_fields->companionJumpTime = 0.f;
        m_fields->companionLastHazard = nullptr;
    }

    void updateModeUI() {
        setButtonText(m_fields->playForMeButton,
            m_fields->playForMe ? "FOR: ON" : "FOR: OFF");
        setButtonText(m_fields->playWithMeButton,
            m_fields->playWithMe ? "WITH: ON" : "WITH: OFF");
        updateStatus();
    }

    void updateStatus() {
        if (!m_fields->status) return;
        const auto count = Mod::get()->getSettingValue<int64_t>("agent-count");
        const auto name = Mod::get()->getSettingValue<std::string>("primary-name");
        const char* mode = m_fields->playForMe ? "FOR ME" :
            (m_fields->playWithMe ? "WITH ME" : "READY");
        auto line = fmt::format("AI {} | {} | {} AGENT{}", mode, name, count,
            count == 1 ? "" : "S");
        if (m_fields->nearestGap >= 0.f && m_fields->playForMe)
            line += fmt::format(" | GAP {:.0f} | J {}", m_fields->nearestGap,
                m_fields->decisions);
        m_fields->status->setString(line.c_str());
    }

    GameObject* findNearestHazard(PlayerObject* player, float& gapOut) {
        GameObject* nearest = nullptr;
        float nearestGap = 100000.f;
        if (!m_objects) {
            gapOut = -1.f;
            return nullptr;
        }
        const auto playerRect = player->getObjectRect();
        for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
            if (!object || object->m_isDisabled || !object->isVisible()) continue;
            if (static_cast<int>(object->m_objectType) != 2) continue;
            const auto hazardRect = object->getObjectRect();
            const float gap = hazardRect.getMinX() - playerRect.getMaxX();
            if (gap >= -6.f && gap < nearestGap) {
                nearestGap = gap;
                nearest = object;
            }
        }
        gapOut = nearest ? nearestGap : -1.f;
        return nearest;
    }

    float jumpTriggerDistance(GameObject* hazard) {
        if (!hazard) return 0.f;
        // Wider hazards need a little more lead time; single spikes do not.
        const float width = hazard->getObjectRect().size.width;
        return std::clamp(18.f + width * 0.34f, 22.f, 38.f);
    }

    bool isCube(PlayerObject* player) {
        return !(player->m_isShip || player->m_isBall || player->m_isBird ||
            player->m_isDart || player->m_isRobot || player->m_isSpider ||
            player->m_isSwing);
    }

    void updateCompanion(PlayerObject* player, float dt) {
        auto companion = m_fields->companion;
        if (!companion || !player) return;

        // Keep the second avatar in the same world, slightly behind the human.
        constexpr float followOffset = 52.f;
        companion->setPosition({player->getPositionX() - followOffset,
            player->getPositionY()});

        float gap = -1.f;
        auto hazard = findNearestHazard(companion, gap);
        const float trigger = jumpTriggerDistance(hazard);
        if (hazard && gap > -6.f && gap <= trigger &&
            hazard != m_fields->companionLastHazard &&
            m_fields->companionJumpTime <= 0.f) {
            m_fields->companionJumpTime = m_fields->companionJumpDuration;
            m_fields->companionLastHazard = hazard;
            ++m_fields->decisions;
            log::info("[AIPlayer][COMPANION] Choice=JUMP gap={:.1f}", gap);
        }

        if (m_fields->companionJumpTime > 0.f) {
            m_fields->companionJumpTime = std::max(0.f,
                m_fields->companionJumpTime - dt);
        }
        const float t = m_fields->companionJumpTime /
            m_fields->companionJumpDuration;
        const float arc = m_fields->companionJumpHeight * 4.f * t * (1.f - t);
        companion->setPosition({player->getPositionX() - followOffset,
            player->getPositionY() + arc});
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        auto player = m_player1;
        if (!player || player->m_isDead) {
            releaseJump();
            if (m_fields->playWithMe) removeCompanion();
            return;
        }

        if (!isCube(player)) {
            releaseJump();
            if (m_fields->status) m_fields->status->setString("AI | CUBE MODE ONLY");
            return;
        }

        float gap = -1.f;
        auto hazard = findNearestHazard(player, gap);
        m_fields->nearestGap = gap;

        if (m_fields->playWithMe) {
            if (!m_fields->companion) createCompanion();
            updateCompanion(player, dt);
        } else if (m_fields->companion) {
            removeCompanion();
        }

        if (m_fields->playForMe) {
            const float trigger = jumpTriggerDistance(hazard);
            const bool shouldJump = player->m_isOnGround && hazard &&
                gap > -6.f && gap <= trigger &&
                hazard != m_fields->lastJumpHazard;
            if (shouldJump && !m_fields->jumpHeld) {
                handleButton(true, 1, true);
                m_fields->jumpHeld = true;
                m_fields->lastJumpHazard = hazard;
                ++m_fields->decisions;
                log::info("[AIPlayer][DECISION] Choice=JUMP gap={:.1f} trigger={:.1f}",
                    gap, trigger);
            } else if (m_fields->jumpHeld) {
                releaseJump();
            }
        } else {
            releaseJump();
        }

        m_fields->hudTimer += dt;
        if (m_fields->hudTimer >= 0.12f) {
            m_fields->hudTimer = 0.f;
            updateStatus();
        }
    }

    void resetLevel() {
        releaseJump();
        removeCompanion();
        m_fields->lastJumpHazard = nullptr;
        m_fields->nearestGap = -1.f;
        m_fields->decisions = 0;
        PlayLayer::resetLevel();
        if (m_fields->playWithMe) createCompanion();
    }

    void onQuit() {
        releaseJump();
        removeCompanion();
        PlayLayer::onQuit();
    }
};

$on_mod(Loaded) {
    log::info("AI Player v0.5.0 loaded. Independent PlayerObject companion and revised hazard timing.");
}
