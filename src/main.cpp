#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <algorithm>
#include <string>

using namespace geode::prelude;

// AI Player v0.4.1
// Cube controller + companion-mode visual prototype.
class $modify(AIPlayerPlayLayer, PlayLayer) {
    struct Fields {
        bool playForMe = false;
        bool playWithMe = false;
        bool jumpHeld = false;
        float hudTimer = 0.f;
        float nearestGap = -1.f;
        unsigned int decisions = 0;
        GameObject* lastJumpHazard = nullptr;
        Ref<CCMenu> menu;
        Ref<CCMenuItemLabel> playForMeButton;
        Ref<CCMenuItemLabel> playWithMeButton;
        Ref<CCLabelBMFont> status;
        Ref<CCSprite> companion;
        float companionJumpTime = 0.f;
        float companionJumpHeight = 0.f;
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;

        auto forMeLabel = CCLabelBMFont::create("FOR ME: OFF", "bigFont.fnt");
        auto forMe = CCMenuItemLabel::create(
            forMeLabel, this, menu_selector(AIPlayerPlayLayer::togglePlayForMe)
        );
        auto withMeLabel = CCLabelBMFont::create("WITH ME: OFF", "bigFont.fnt");
        auto withMe = CCMenuItemLabel::create(
            withMeLabel, this, menu_selector(AIPlayerPlayLayer::togglePlayWithMe)
        );

        auto menu = CCMenu::create(forMe, withMe, nullptr);
        menu->setPosition({0.f, 0.f});
        forMe->setPosition({65.f, 34.f});
        forMe->setScale(0.48f);
        withMe->setPosition({165.f, 34.f});
        withMe->setScale(0.48f);
        this->addChild(menu, 10000);

        auto status = CCLabelBMFont::create("AI PLAYER | READY", "goldFont.fnt");
        status->setAnchorPoint({0.f, 0.5f});
        status->setPosition({12.f, 62.f});
        status->setScale(0.30f);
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
        log::info("[AIPlayer] Play For Me: {}", m_fields->playForMe ? "ON" : "OFF");
    }

    void togglePlayWithMe(CCObject*) {
        m_fields->playWithMe = !m_fields->playWithMe;
        if (m_fields->playWithMe) {
            m_fields->playForMe = false;
            releaseJump();
        } else {
            removeCompanion();
        }
        updateModeUI();
        log::info("[AIPlayer] Play With Me: {}", m_fields->playWithMe ? "ON" : "OFF");
    }

    void releaseJump() {
        if (m_fields->jumpHeld) {
            handleButton(false, 1, true);
            m_fields->jumpHeld = false;
        }
    }

    void removeCompanion() {
        if (m_fields->companion) {
            m_fields->companion->removeFromParentAndCleanup(true);
            m_fields->companion = nullptr;
        }
        m_fields->companionJumpTime = 0.f;
        m_fields->companionJumpHeight = 0.f;
    }

    void updateModeUI() {
        setButtonText(m_fields->playForMeButton,
            m_fields->playForMe ? "FOR ME: ON" : "FOR ME: OFF");
        setButtonText(m_fields->playWithMeButton,
            m_fields->playWithMe ? "WITH ME: ON" : "WITH ME: OFF");
        updateStatus();
    }

    void updateStatus() {
        if (!m_fields->status) return;
        const auto count = Mod::get()->getSettingValue<int64_t>("agent-count");
        const auto name = Mod::get()->getSettingValue<std::string>("primary-name");
        std::string line;
        if (m_fields->playForMe) line = "PLAY FOR ME";
        else if (m_fields->playWithMe) line = "PLAY WITH ME";
        else line = "AI PLAYER | READY";
        line += fmt::format(" | {} | AGENTS {}", name, count);
        if (m_fields->nearestGap >= 0.f && m_fields->playForMe)
            line += fmt::format(" | GAP {:.0f} | D {}", m_fields->nearestGap, m_fields->decisions);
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

    bool isCube(PlayerObject* player) {
        return !(player->m_isShip || player->m_isBall || player->m_isBird ||
            player->m_isDart || player->m_isRobot || player->m_isSpider ||
            player->m_isSwing);
    }

    void ensureCompanion(PlayerObject* player) {
        if (m_fields->companion || !player) return;
        auto sprite = CCSprite::createWithTexture(player->getTexture(), player->getTextureRect());
        if (!sprite) return;
        sprite->setOpacity(145);
        sprite->setColor({100, 220, 255});
        sprite->setScale(player->getScale() * 0.82f);
        this->addChild(sprite, player->getZOrder() + 1);
        m_fields->companion = sprite;
    }

    void updateCompanion(PlayerObject* player, GameObject* hazard, float gap, float dt) {
        ensureCompanion(player);
        if (!m_fields->companion) return;

        auto sprite = m_fields->companion;
        sprite->setTexture(player->getTexture());
        sprite->setTextureRect(player->getTextureRect(), player->isTextureRectRotated(), player->getContentSize());
        sprite->setFlipX(player->isFlipX());
        sprite->setRotation(player->getRotation());

        if (hazard && gap > 0.f && gap < 92.f && player->m_isOnGround &&
            hazard != m_fields->lastJumpHazard) {
            m_fields->companionJumpTime = 0.34f;
            m_fields->companionJumpHeight = 52.f;
            m_fields->lastJumpHazard = hazard;
            ++m_fields->decisions;
            log::info("[AIPlayer][COMPANION] Choice=JUMP gap={:.1f}", gap);
        }

        if (m_fields->companionJumpTime > 0.f) {
            m_fields->companionJumpTime = std::max(0.f, m_fields->companionJumpTime - dt);
        }
        const float t = m_fields->companionJumpTime / 0.34f;
        const float arc = m_fields->companionJumpHeight * 4.f * t * (1.f - t);
        sprite->setPosition({player->getPositionX(), player->getPositionY() + 46.f + arc});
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
            if (m_fields->status) m_fields->status->setString("CUBE MODE ONLY");
            return;
        }

        float gap = -1.f;
        auto hazard = findNearestHazard(player, gap);
        m_fields->nearestGap = gap;

        if (m_fields->playWithMe) {
            updateCompanion(player, hazard, gap, dt);
        } else if (m_fields->companion) {
            removeCompanion();
        }

        if (m_fields->playForMe) {
            // Larger look-ahead and per-hazard locking avoid late/repeated decisions.
            // The controller now reacts before the hazard enters the old 48-unit window.
            const bool shouldJump = player->m_isOnGround && hazard &&
                gap > 2.f && gap < 92.f && hazard != m_fields->lastJumpHazard;
            if (shouldJump && !m_fields->jumpHeld) {
                handleButton(true, 1, true);
                m_fields->jumpHeld = true;
                m_fields->lastJumpHazard = hazard;
                ++m_fields->decisions;
                log::info("[AIPlayer][DECISION] Choice=JUMP gap={:.1f} decisions={}",
                    gap, m_fields->decisions);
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
    }

    void onQuit() {
        releaseJump();
        removeCompanion();
        PlayLayer::onQuit();
    }
};

$on_mod(Loaded) {
    log::info("AI Player v0.4.1 loaded. Dual modes and configurable agent profile ready.");
}
