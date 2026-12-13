#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <algorithm>
#include <cmath>
#include <string>

using namespace geode::prelude;

// AI Player v1.0.0
// Independent companion PlayerObject with its own physics and collision pass.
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
        Ref<CCLayer> companionContainer;
        Ref<PlayerObject> companionPlayer;
        bool companionActive = false;
        bool companionFailed = false;
        bool companionJumpHeld = false;
        GameObject* lastGapPlatform = nullptr;
        GameObject* companionLastGapPlatform = nullptr;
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

    PlayerObject* getCompanion() {
        return m_fields->companionPlayer.data();
    }

    void createCompanion() {
        if (m_fields->companionActive || m_fields->companionFailed ||
            !m_player1 || !m_objectLayer) return;
        auto container = CCLayer::create();
        if (!container) return;
        container->setVisible(true);
        m_objectLayer->addChild(container, 5);
        auto companion = PlayerObject::create(1, 1, this, container, true);
        if (!companion) {
            container->removeFromParentAndCleanup(true);
            log::error("[AIPlayer] Could not create independent PlayerObject");
            return;
        }
        container->addChild(companion);
        companion->copyAttributes(m_player1);
        auto p1pos = m_player1->getPosition();
        companion->setPosition({p1pos.x - 64.f, p1pos.y});
        companion->setRotation(m_player1->getRotation());
        companion->setOpacity(230);
        companion->setColor({100, 220, 255});
        companion->setVisible(true);
        m_fields->companionContainer = container;
        m_fields->companionPlayer = companion;
        m_fields->companionActive = true;
        m_fields->companionFailed = false;
        m_fields->companionJumpHeld = false;
        m_fields->companionLastHazard = nullptr;
        m_fields->companionLastGapPlatform = nullptr;
        log::info("[AIPlayer] Independent companion created; native dual mode untouched");
    }

    void removeCompanion() {
        auto companion = getCompanion();
        if (companion && m_fields->companionJumpHeld) {
            companion->releaseButton(static_cast<PlayerButton>(1));
            m_fields->companionJumpHeld = false;
        }
        if (m_fields->companionContainer) {
            m_fields->companionContainer->removeFromParentAndCleanup(true);
        }
        m_fields->companionPlayer = nullptr;
        m_fields->companionContainer = nullptr;
        m_fields->companionActive = false;
        m_fields->companionFailed = false;
        m_fields->companionLastHazard = nullptr;
        m_fields->companionLastGapPlatform = nullptr;
    }

    void stepCompanion(float dt) {
        auto p = getCompanion();
        if (!p || p->m_isDead || !m_fields->companionActive) return;
        p->m_totalTime += dt / 60.0;
        p->resetTouchedRings(false);
        p->m_collisionLogTop->removeAllObjects();
        p->m_collisionLogBottom->removeAllObjects();
        p->m_collisionLogLeft->removeAllObjects();
        p->m_collisionLogRight->removeAllObjects();
        p->m_prevCollisionBottom = p->m_lastCollisionBottom;
        p->m_prevCollisionTop = p->m_lastCollisionTop;
        p->m_lastCollisionBottom = -1;
        p->m_lastCollisionTop = -1;
        p->m_lastCollisionLeft = -1;
        p->m_lastCollisionRight = -1;
        p->updateInternalActions(dt);
        p->update(dt);
        checkCollisions(p, dt, false);
        p->m_unkUnused3 = p->getRotation();
        p->updateRotation(dt);
        p->m_shipRotation = p->getPosition();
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

    GameObject* findNearestObstacle(PlayerObject* player, float& gapOut) {
        GameObject* nearest = nullptr;
        float nearestGap = 100000.f;
        if (!m_objects) {
            gapOut = -1.f;
            return nullptr;
        }
        const auto playerRect = player->getObjectRect();
        for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
            if (!object || object->m_isDisabled || !object->isVisible()) continue;
            const int type = static_cast<int>(object->m_objectType);
            // 0 = Solid block, 2 = Hazard. Other object types are not jump targets.
            if (type != 0 && type != 2) continue;
            const auto obstacleRect = object->getObjectRect();
            // Only react to objects whose hitboxes intersect the player's
            // current vertical lane. This excludes spikes safely underneath
            // a platform and spikes overhead that are not in the jump path.
            const bool verticalOverlap =
                obstacleRect.getMaxY() > playerRect.getMinY() + 3.f &&
                obstacleRect.getMinY() < playerRect.getMaxY() - 3.f;
            if (!verticalOverlap) continue;

            // A solid floor/platform is support, not a wall to jump over.
            if (type == 0 &&
                obstacleRect.getMaxY() <= playerRect.getMinY() + 5.f)
                continue;
            const float gap = obstacleRect.getMinX() - playerRect.getMaxX();
            if (gap >= -6.f && gap < nearestGap) {
                nearestGap = gap;
                nearest = object;
            }
        }
        gapOut = nearest ? nearestGap : -1.f;
        return nearest;
    }

    // Detect the edge of the platform the player is standing on, then
    // verify that another reachable platform exists beyond the gap.
    bool findGapAhead(PlayerObject* player, GameObject*& landingPlatform,
        float& edgeGap) {
        landingPlatform = nullptr;
        edgeGap = -1.f;
        if (!player || !m_objects || !player->m_isOnGround) return false;

        const auto pr = player->getObjectRect();
        GameObject* support = nullptr;
        float supportRight = -100000.f;

        for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
            if (!object || object->m_isDisabled || !object->isVisible() ||
                static_cast<int>(object->m_objectType) != 0) continue;
            const auto r = object->getObjectRect();
            const float floorDelta = std::abs(r.getMaxY() - pr.getMinY());
            const bool underFeet = r.getMaxX() > pr.getMinX() + 4.f &&
                r.getMinX() < pr.getMaxX() - 4.f;
            if (floorDelta <= 18.f && underFeet && r.getMaxX() > supportRight) {
                support = object;
                supportRight = r.getMaxX();
            }
        }
        if (!support) return false;

        // Merge neighboring blocks into one continuous platform.
        bool extended = true;
        while (extended) {
            extended = false;
            for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
                if (!object || object->m_isDisabled || !object->isVisible() ||
                    static_cast<int>(object->m_objectType) != 0 || object == support)
                    continue;
                const auto r = object->getObjectRect();
                if (std::abs(r.getMaxY() - pr.getMinY()) > 18.f) continue;
                if (r.getMinX() <= supportRight + 4.f &&
                    r.getMaxX() > supportRight) {
                    supportRight = r.getMaxX();
                    support = object;
                    extended = true;
                }
            }
        }

        edgeGap = supportRight - pr.getMaxX();
        // Do not jump merely because a gap is visible far ahead. Jumping at
        // 90px before the edge can consume most of the airtime before takeoff
        // reaches the gap, making the Cube land in its middle.
        const float speed = std::max(1.f, std::abs(player->m_playerSpeed));
        const float takeoffWindow = std::clamp(speed * 4.5f + pr.size.width * 0.15f,
            34.f, 76.f);
        if (edgeGap < -3.f || edgeGap > takeoffWindow) return false;

        float bestStart = 100000.f;
        for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
            if (!object || object->m_isDisabled || !object->isVisible() ||
                static_cast<int>(object->m_objectType) != 0 || object == support)
                continue;
            const auto r = object->getObjectRect();
            const float verticalDelta = r.getMaxY() - pr.getMinY();
            const float gapWidth = r.getMinX() - supportRight;
            if (verticalDelta < -18.f || verticalDelta > 72.f ||
                gapWidth < 2.f || gapWidth > 260.f)
                continue;

            // Estimate how far a normal Cube jump travels before it descends
            // to the landing platform's height. Reject gaps outside that range.
            float vy = 10.5f;
            float flightFrames = 0.f;
            for (int frame = 1; frame <= 42; ++frame) {
                vy -= 0.958f;
                const float dy = 10.5f * frame -
                    0.958f * static_cast<float>(frame * (frame + 1)) * 0.5f;
                if (vy < 0.f && dy <= verticalDelta) {
                    flightFrames = static_cast<float>(frame);
                    break;
                }
            }
            if (flightFrames <= 0.f) continue;
            const float jumpReach = std::abs(player->m_playerSpeed) * flightFrames +
                pr.size.width - 8.f;
            const float distanceToLanding = r.getMinX() - pr.getMaxX();
            if (distanceToLanding > jumpReach) continue;

            if (r.getMinX() < bestStart) {
                bestStart = r.getMinX();
                landingPlatform = object;
            }
        }
        return landingPlatform != nullptr;
    }


    // Frame-by-frame Cube prediction using the live player's measured velocity.
    int simulateCubeDeathFrame(PlayerObject* player, bool jumpNow) {
        if (!player || !m_objects) return -1;
        auto start = player->getObjectRect();
        float x = start.getMinX(), y = start.getMinY();
        float vx = std::max(0.1f, std::abs(player->m_playerSpeed));
        float vy = player->m_yVelocity;
        bool grounded = player->m_isOnGround;
        const float w = start.size.width, h = start.size.height;
        constexpr float gravity = 0.958f, jumpVelocity = 10.5f;
        constexpr int horizon = 42;
        for (int frame = 0; frame < horizon; ++frame) {
            if (frame == 0 && jumpNow && grounded) {
                vy = jumpVelocity;
                grounded = false;
            }
            if (!grounded) {
                vy = std::max(-16.f, vy - gravity);
                y += vy;
            }
            x += vx;
            CCRect predicted(x, y, w, h);
            for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
                if (!object || object->m_isDisabled || !object->isVisible()) continue;
                if (static_cast<int>(object->m_objectType) != 2) continue;
                if (predicted.intersectsRect(object->getObjectRect())) return frame;
            }
        }
        return -1;
    }

    bool shouldPredictiveCubeJump(PlayerObject* player) {
        if (!player || !player->m_isOnGround) return false;
        const int coastDeath = simulateCubeDeathFrame(player, false);
        if (coastDeath < 0) return false;
        const int jumpDeath = simulateCubeDeathFrame(player, true);
        return jumpDeath < 0 || jumpDeath > coastDeath;
    }

    float jumpTriggerDistance(GameObject* obstacle) {
        if (!obstacle) return 0.f;
        const auto rect = obstacle->getObjectRect();
        const float width = rect.size.width;
        const float height = rect.size.height;
        const int type = static_cast<int>(obstacle->m_objectType);
        if (type == 0) {
            // Solid blocks must be cleared before the Cube reaches their side.
            // Give taller/wider blocks extra reaction distance.
            return std::clamp(34.f + width * 0.24f + height * 0.12f,
                42.f, 68.f);
        }
        // Spikes keep a shorter, width-aware trigger distance.
        return std::clamp(18.f + width * 0.34f, 22.f, 38.f);
    }

    bool isCube(PlayerObject* player) {
        return !(player->m_isShip || player->m_isBall || player->m_isBird ||
            player->m_isDart || player->m_isRobot || player->m_isSpider ||
            player->m_isSwing);
    }

    void updateCompanion() {
        auto companion = getCompanion();
        if (!companion || companion->m_isDead || !isCube(companion)) return;

        float gap = -1.f;
        auto obstacle = findNearestObstacle(companion, gap);
        GameObject* landingPlatform = nullptr;
        float platformEdgeGap = -1.f;
        const bool gapAhead = findGapAhead(companion, landingPlatform, platformEdgeGap) &&
            landingPlatform != m_fields->companionLastGapPlatform;
        const float trigger = jumpTriggerDistance(obstacle);
        const bool obstacleJump = companion->m_isOnGround && obstacle &&
            gap > -6.f && gap <= trigger &&
            obstacle != m_fields->companionLastHazard;
        const bool shouldJump = obstacleJump || gapAhead;

        if (shouldJump && !m_fields->companionJumpHeld) {
            companion->pushButton(static_cast<PlayerButton>(1));
            m_fields->companionJumpHeld = true;
            if (obstacleJump) m_fields->companionLastHazard = obstacle;
            if (gapAhead) m_fields->companionLastGapPlatform = landingPlatform;
            ++m_fields->decisions;
            log::info("[AIPlayer][COMPANION] Choice=JUMP obstacleGap={:.1f} platformEdge={:.1f}",
                gap, platformEdgeGap);
        } else if (m_fields->companionJumpHeld) {
            companion->releaseButton(static_cast<PlayerButton>(1));
            m_fields->companionJumpHeld = false;
        }
    }

    // Geode's generated 2.2091 binding exposes destroyPlayer with
    // (PlayerObject*, GameObject*) parameters. Identify the actual victim
    // before delegating to the engine's dual-death routine.
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        auto companion = getCompanion();
        if (m_fields->playWithMe && companion && player == companion) {
            companion->playerDestroyed(true);
            companion->setVisible(false);
            companion->releaseButton(static_cast<PlayerButton>(1));
            m_fields->companionJumpHeld = false;
            m_fields->companionActive = false;
            m_fields->companionFailed = true;
            log::info("[AIPlayer][COMPANION] Independent player died; primary player unaffected.");
            return;
        }
        PlayLayer::destroyPlayer(player, object);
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
        auto hazard = findNearestObstacle(player, gap);
        m_fields->nearestGap = gap;

        if (m_fields->playWithMe) {
            if (!m_fields->companionActive && !m_fields->companionFailed) createCompanion();
            updateCompanion();
            stepCompanion(dt);
        } else if (m_fields->companionPlayer) {
            removeCompanion();
        }

        if (m_fields->playForMe) {
            GameObject* landingPlatform = nullptr;
            float platformEdgeGap = -1.f;
            const bool gapAhead = findGapAhead(player, landingPlatform, platformEdgeGap) &&
                landingPlatform != m_fields->lastGapPlatform;
            const float trigger = jumpTriggerDistance(hazard);
            const bool predictedHazardJump = shouldPredictiveCubeJump(player);
            const bool obstacleJump = predictedHazardJump ||
                (player->m_isOnGround && hazard && gap > -6.f &&
                 gap <= trigger && hazard != m_fields->lastJumpHazard);
            const bool shouldJump = obstacleJump || gapAhead;
            if (shouldJump && !m_fields->jumpHeld) {
                handleButton(true, 1, true);
                m_fields->jumpHeld = true;
                if (obstacleJump) m_fields->lastJumpHazard = hazard;
                if (gapAhead) m_fields->lastGapPlatform = landingPlatform;
                ++m_fields->decisions;
                log::info("[AIPlayer][DECISION] Choice=JUMP obstacleGap={:.1f} platformEdge={:.1f} trigger={:.1f}",
                    gap, platformEdgeGap, trigger);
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
        m_fields->lastGapPlatform = nullptr;
        m_fields->companionFailed = false;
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
    log::info("AI Player v1.0.0 loaded. Independent companion physics and adaptive platform-gap timing enabled.");
}
