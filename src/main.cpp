#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <algorithm>
#include <cmath>
#include <string>

using namespace geode::prelude;

// AI Player v1.0.1
// Independent companion PlayerObject with its own substep physics and collision pass.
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

        // Avoid the PlayLayer::postUpdate virtual hook: run the AI through
        // Cocos scheduling so no virtual address lookup is needed at load.
        this->schedule(schedule_selector(AIPlayerPlayLayer::aiUpdate), 0.f);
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
        companion->m_isLocked = false;
        companion->m_inputsLocked = false;
        companion->m_controlsDisabled = false;
        companion->m_isOnGround = m_player1->m_isOnGround;
        companion->m_touchingGround = m_player1->m_touchingGround;
        companion->m_lastPosition = companion->getPosition();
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
        if (!p || p->m_isDead || !m_fields->companionActive || !m_player1) return;

        p->m_isLocked = false;
        p->m_inputsLocked = false;
        p->m_controlsDisabled = false;
        p->m_playerSpeed = m_player1->m_playerSpeed;
        p->m_speedMultiplier = m_player1->m_speedMultiplier;
        p->m_isGoingLeft = m_player1->m_isGoingLeft;

        // Match GD 2.2.091's subdivided physics cadence.
        const float warp = std::max(0.01f, std::min(1.f, m_gameState.m_timeWarp));
        const int baseSteps = std::clamp(
            static_cast<int>(std::lround(dt * 60.f / warp * 4.f)), 1, 16);
        const int steps = std::clamp(baseSteps * 2, 2, 32);
        const float subDt = dt / static_cast<float>(steps);

        for (int i = 0; i < steps; ++i) {
            p->m_totalTime += subDt;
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
            p->updateInternalActions(subDt);
            p->update(subDt);
            checkCollisions(p, subDt, false);
            p->m_lastRotation = p->getRotation();
            p->updateRotation(subDt);
            p->m_lastPlayerPos = p->getPosition();
        }

        // Keep a separate vertical trajectory while following the primary
        // player's horizontal progress in the scrolling level.
        p->setPositionX(m_player1->getPositionX() - 64.f);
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
        if (!player || !m_objects ||
            (!player->m_isOnGround && !player->m_touchingGround)) return false;

        const auto pr = player->getObjectRect();
        const float footY = pr.getMinY();

        auto supportAt = [&](float x, GameObject*& found) -> bool {
            found = nullptr;
            float bestDelta = 100000.f;
            for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
                if (!object || object->m_isDisabled || !object->isVisible() ||
                    static_cast<int>(object->m_objectType) != 0) continue;
                const auto r = object->getObjectRect();
                if (x < r.getMinX() - 1.f || x > r.getMaxX() + 1.f) continue;
                const float delta = std::abs(r.getMaxY() - footY);
                if (delta <= 18.f && delta < bestDelta) {
                    bestDelta = delta;
                    found = object;
                }
            }
            return found != nullptr;
        };

        GameObject* currentSupport = nullptr;
        if (!supportAt(pr.getMaxX() - 3.f, currentSupport)) return false;
        float supportRight = currentSupport->getObjectRect().getMaxX();

        bool extended = true;
        while (extended) {
            extended = false;
            for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
                if (!object || object->m_isDisabled || !object->isVisible() ||
                    static_cast<int>(object->m_objectType) != 0) continue;
                const auto r = object->getObjectRect();
                if (std::abs(r.getMaxY() - footY) > 18.f) continue;
                if (r.getMinX() <= supportRight + 3.f && r.getMaxX() > supportRight) {
                    supportRight = r.getMaxX();
                    extended = true;
                }
            }
        }

        edgeGap = supportRight - pr.getMaxX();
        const float speed = std::max(1.f, static_cast<float>(std::abs(
            player->m_playerSpeed * player->m_speedMultiplier)));
        const float takeoffWindow = std::clamp(
            speed * 4.5f + pr.size.width * 0.15f, 36.f, 82.f);
        if (edgeGap < -4.f || edgeGap > takeoffWindow) return false;

        bool gapOpened = false;
        GameObject* nextPlatform = nullptr;
        for (float x = supportRight + 4.f; x <= supportRight + 264.f; x += 4.f) {
            GameObject* support = nullptr;
            if (!supportAt(x, support)) {
                gapOpened = true;
                continue;
            }
            if (!gapOpened) continue;

            const auto r = support->getObjectRect();
            const float verticalDelta = r.getMaxY() - footY;
            const float gapWidth = r.getMinX() - supportRight;
            if (verticalDelta < -18.f || verticalDelta > 76.f ||
                gapWidth < 2.f || gapWidth > 264.f) continue;
            nextPlatform = support;
            break;
        }

        if (!nextPlatform) return false;
        const float landingDistance =
            nextPlatform->getObjectRect().getMinX() - pr.getMaxX();
        const float maxReach = speed * 30.f + pr.size.width + 24.f;
        if (landingDistance > maxReach) return false;
        return true;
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

    void aiUpdate(float dt) {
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
    log::info("AI Player v1.0.2 loaded. AI loop scheduled without PlayLayer::postUpdate virtual hook.");
}
