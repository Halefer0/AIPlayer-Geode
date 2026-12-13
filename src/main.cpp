#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <algorithm>
#include <cmath>
#include <string>

using namespace geode::prelude;

// AI Player v1.5.10
// Native dual-player companion with Globed-style death isolation and safer hazard decisions.
class $modify(AIPlayerPlayLayer, PlayLayer) {
    static void onModify(auto& self) {
        // Match Globed's late destroyPlayer hook so the companion death can be
        // intercepted before vanilla dual-mode death propagation runs.
        (void) self.setHookPriority("PlayLayer::destroyPlayer", -9999);
    }
    struct Fields {
        bool playForMe = false;
        bool playWithMe = false;
        bool jumpHeld = false;
        float hudTimer = 0.f;
        float nearestGap = -1.f;
        float lastEdgeGap = -1.f;
        float companionEdgeGap = -1.f;
        unsigned int decisions = 0;
        GameObject* lastJumpHazard = nullptr;
        GameObject* companionLastHazard = nullptr;
        GameObject* companionDeathObject = nullptr;
        Ref<CCMenu> menu;
        Ref<CCMenuItemLabel> playForMeButton;
        Ref<CCMenuItemLabel> playWithMeButton;
        Ref<CCLabelBMFont> status;
        Ref<CCLayer> companionContainer;
        Ref<PlayerObject> companionPlayer;
        bool companionActive = false;
        bool companionFailed = false;
        bool companionJumpHeld = false;
        bool companionOwnsDualMode = false;
        bool previousUnlinkDualGravity = false;
        bool previousTwoPlayerMode = false;
        bool changedTwoPlayerMode = false;
        float jumpHoldTimer = 0.f;
        float companionJumpHoldTimer = 0.f;
        float jumpHoldTarget = 0.08f;
        float companionJumpHoldTarget = 0.08f;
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
        m_fields->jumpHoldTimer = 0.f;
        m_fields->jumpHoldTarget = 0.08f;
    }

    PlayerObject* getCompanion() {
        return m_fields->companionActive ? m_player2 : nullptr;
    }

    void createCompanion() {
        if (m_fields->companionActive || m_fields->companionFailed ||
            !m_player1 || !m_levelSettings) return;

        // Use Geometry Dash's native second PlayerObject. The engine now owns
        // its update, movement, collision, rotation and world progression.
        m_fields->previousTwoPlayerMode = m_levelSettings->m_twoPlayerMode;
        m_fields->changedTwoPlayerMode = !m_levelSettings->m_twoPlayerMode;
        m_fields->previousUnlinkDualGravity = m_gameState.m_unlinkDualGravity;

        if (!m_gameState.m_isDualMode) {
            m_fields->companionOwnsDualMode = true;
            m_levelSettings->m_twoPlayerMode = true;
            m_gameState.m_unlinkDualGravity = true;
            toggleDualMode(nullptr, true, m_player1, true);
        } else {
            m_fields->companionOwnsDualMode = false;
            // In an existing dual level, preserve its native dual setup.
            m_levelSettings->m_twoPlayerMode = true;
        }

        auto companion = m_player2;
        if (!companion) {
            log::error("[AIPlayer] Native m_player2 was not created by dual mode");
            if (m_fields->companionOwnsDualMode) {
                toggleDualMode(nullptr, false, m_player1, true);
                m_fields->companionOwnsDualMode = false;
            }
            m_levelSettings->m_twoPlayerMode = m_fields->previousTwoPlayerMode;
            m_gameState.m_unlinkDualGravity = m_fields->previousUnlinkDualGravity;
            return;
        }

        companion->copyAttributes(m_player1);
        const auto p1pos = m_player1->getPosition();
        companion->setPosition({p1pos.x - 64.f, p1pos.y});
        companion->m_lastPosition = companion->getPosition();
        companion->m_isOnGround = m_player1->m_isOnGround;
        companion->m_touchingGround = m_player1->m_touchingGround;
        companion->m_inputsLocked = false;
        companion->m_controlsDisabled = false;
        companion->m_isLocked = false;
        companion->m_playEffects = false;
        companion->m_hasNoEffects = true;
        companion->setColor({100, 220, 255});
        companion->setOpacity(230);
        companion->setVisible(true);

        m_fields->companionContainer = nullptr;
        m_fields->companionPlayer = companion;
        m_fields->companionActive = true;
        m_fields->companionFailed = false;
        m_fields->companionJumpHeld = false;
        m_fields->companionLastHazard = nullptr;
        m_fields->companionDeathObject = nullptr;
        m_fields->companionLastGapPlatform = nullptr;
        log::info("[AIPlayer] Play With Me now controls native GJBaseGameLayer::m_player2");
    }

    void removeCompanion() {
        auto companion = getCompanion();
        if (companion && m_fields->companionJumpHeld) {
            companion->releaseButton(PlayerButton::Jump);
            m_fields->companionJumpHeld = false;
        }

        m_fields->companionActive = false;
        m_fields->companionFailed = false;
        m_fields->companionPlayer = nullptr;
        m_fields->companionContainer = nullptr;
        m_fields->companionLastHazard = nullptr;
        m_fields->companionDeathObject = nullptr;
        m_fields->companionLastGapPlatform = nullptr;

        if (m_fields->companionOwnsDualMode && m_gameState.m_isDualMode) {
            toggleDualMode(nullptr, false, m_player1, true);
        }
        m_fields->companionOwnsDualMode = false;

        if (m_levelSettings && m_fields->changedTwoPlayerMode)
            m_levelSettings->m_twoPlayerMode = m_fields->previousTwoPlayerMode;
        m_fields->changedTwoPlayerMode = false;
        m_gameState.m_unlinkDualGravity = m_fields->previousUnlinkDualGravity;
    }

    $override
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        // Globed-style isolation: intercept the non-primary player before the
        // vanilla dual-mode handler propagates its death to the other player.
        if (m_fields->playWithMe && player && player == m_player2) {
            player->releaseButton(PlayerButton::Jump);
            player->setVisible(false);
            player->m_isDead = true;
            m_fields->companionDeathObject = object;
            m_fields->companionJumpHeld = false;
            m_fields->companionActive = false;
            m_fields->companionFailed = true;
            log::info("[AIPlayer][COMPANION] Native P2 death intercepted before dual-mode propagation");
            return;
        }

        // If vanilla dual mode reports the same collision against P1 after
        // P2's death, suppress only that matching event. P1 still dies to
        // independent hazards, spikes and ordinary level collisions.
        if (m_fields->playWithMe && player == m_player1 &&
            m_fields->companionFailed && object &&
            object == m_fields->companionDeathObject) {
            log::info("[AIPlayer][COMPANION] Suppressed matching dual-mode death propagation to P1");
            return;
        }

        PlayLayer::destroyPlayer(player, object);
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

    static bool isSupportObject(GameObject* object) {
        if (!object) return false;
        const auto type = object->getType();
        return type == GameObjectType::Solid ||
            type == GameObjectType::Slope ||
            type == GameObjectType::Breakable;
    }

    static bool isHazardObject(GameObject* object) {
        if (!object) return false;
        const auto type = object->getType();
        return type == GameObjectType::Hazard ||
            type == GameObjectType::AnimatedHazard;
    }

    // A solid floor shields the player from hazards underneath it. Do not
    // treat those spikes as an obstacle while the player is safely standing
    // on the covering platform.
    bool isHazardCoveredBySupport(PlayerObject* player, GameObject* hazard) {
        if (!player || !hazard ||
            !(player->m_isOnGround || player->m_touchingGround)) return false;

        const auto playerRect = player->getObjectRect();
        const auto hazardRect = hazard->getObjectRect();
        const float footY = playerRect.getMinY();
        const float centerX = (playerRect.getMinX() + playerRect.getMaxX()) * 0.5f;

        GameObject* support = player->m_lastGroundObject;
        auto validSupport = [&](GameObject* candidate) {
            if (!candidate || !isSupportObject(candidate) ||
                candidate->m_isDisabled || candidate->m_isGroupDisabled ||
                !candidate->isVisible()) return false;
            const auto r = candidate->getObjectRect();
            return std::abs(r.getMaxY() - footY) <= 18.f &&
                centerX >= r.getMinX() - 2.f &&
                centerX <= r.getMaxX() + 2.f;
        };

        if (!validSupport(support)) {
            support = nullptr;
            float bestDelta = 100000.f;
            if (m_objects) {
                for (auto* candidate : CCArrayExt<GameObject*>(m_objects)) {
                    if (!candidate || !isSupportObject(candidate) ||
                        candidate->m_isDisabled || candidate->m_isGroupDisabled ||
                        !candidate->isVisible()) continue;
                    const auto r = candidate->getObjectRect();
                    if (centerX < r.getMinX() - 2.f ||
                        centerX > r.getMaxX() + 2.f) continue;
                    const float delta = std::abs(r.getMaxY() - footY);
                    if (delta <= 18.f && delta < bestDelta) {
                        bestDelta = delta;
                        support = candidate;
                    }
                }
            }
        }
        if (!support) return false;

        const auto supportRect = support->getObjectRect();
        const bool coversHazardHorizontally =
            hazardRect.getMaxX() > supportRect.getMinX() + 1.f &&
            hazardRect.getMinX() < supportRect.getMaxX() - 1.f;
        const bool hazardIsBelowFloor =
            hazardRect.getMaxY() <= supportRect.getMaxY() + 8.f;
        return coversHazardHorizontally && hazardIsBelowFloor;
    }

    // Elevated spikes are not a reason to jump immediately: jumping toward
    // them can put the cube directly into their hitbox. Hold the decision
    // until the hazard has passed behind the player.
    bool hasElevatedHazardAhead(PlayerObject* player) {
        if (!player || !m_objects) return false;
        const auto playerRect = player->getObjectRect();
        const float footY = playerRect.getMinY();

        for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
            if (!object || object->m_isDisabled || object->m_isGroupDisabled ||
                !object->isVisible() || !isHazardObject(object)) continue;
            if (isHazardCoveredBySupport(player, object)) continue;

            const auto hazardRect = object->getObjectRect();
            const float horizontalGap = hazardRect.getMinX() - playerRect.getMaxX();
            const bool notPassedYet = hazardRect.getMaxX() >= playerRect.getMinX() - 2.f;
            const bool withinLookahead = horizontalGap <= 320.f;
            const bool elevated = hazardRect.getMinY() > footY + 12.f;
            if (notPassedYet && withinLookahead && elevated) return true;
        }
        return false;
    }

    GameObject* findNearestObstacle(PlayerObject* player, float& gapOut) {
        GameObject* nearest = nullptr;
        float nearestGap = 100000.f;
        if (!player || !m_objects) {
            gapOut = -1.f;
            return nullptr;
        }

        const auto playerRect = player->getObjectRect();
        for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
            if (!object || object->m_isDisabled || object->m_isGroupDisabled ||
                !object->isVisible()) continue;
            if (!isSupportObject(object) && !isHazardObject(object)) continue;
            if (isHazardObject(object) && isHazardCoveredBySupport(player, object)) continue;

            const auto obstacleRect = object->getObjectRect();
            const bool verticalOverlap =
                obstacleRect.getMaxY() > playerRect.getMinY() + 3.f &&
                obstacleRect.getMinY() < playerRect.getMaxY() - 3.f;
            if (!verticalOverlap) continue;

            if (isSupportObject(object) &&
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

    // Sample support beneath the player's CENTER. Sampling the leading edge
    // loses the platform as soon as half the Cube overhangs it, too late to jump.
    bool findGapAhead(PlayerObject* player, GameObject*& landingPlatform,
        GameObject*& takeoffPlatform, float& edgeGap) {
        landingPlatform = nullptr;
        takeoffPlatform = nullptr;
        edgeGap = -1.f;
        if (!player || !m_objects) return false;

        const auto pr = player->getObjectRect();
        const float footY = pr.getMinY();
        const float centerX = (pr.getMinX() + pr.getMaxX()) * 0.5f;

        auto supportAt = [&](float x, GameObject*& found, float tolerance) -> bool {
            found = nullptr;
            float bestDelta = 100000.f;
            for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
                if (!object || object->m_isDisabled || object->m_isGroupDisabled ||
                    !object->isVisible() || !isSupportObject(object)) continue;
                const auto r = object->getObjectRect();
                if (x < r.getMinX() - 1.f || x > r.getMaxX() + 1.f) continue;
                const float delta = std::abs(r.getMaxY() - footY);
                if (delta <= tolerance && delta < bestDelta) {
                    bestDelta = delta;
                    found = object;
                }
            }
            return found != nullptr;
        };

        GameObject* currentSupport = nullptr;
        // Never trust m_lastGroundObject by itself: it can still reference the
        // previous platform after the player has started falling.
        const bool grounded = player->m_isOnGround || player->m_touchingGround ||
            (player->m_collisionLogBottom &&
             player->m_collisionLogBottom->count() > 0);
        if (!grounded) return false;

        auto actualSupport = player->m_lastGroundObject;
        if (actualSupport && isSupportObject(actualSupport) &&
            !actualSupport->m_isDisabled && !actualSupport->m_isGroupDisabled &&
            actualSupport->isVisible()) {
            currentSupport = actualSupport;
        } else if (!supportAt(centerX, currentSupport, 14.f)) {
            return false;
        }
        const float supportTop = currentSupport->getObjectRect().getMaxY();
        if (std::abs(supportTop - footY) > 14.f) return false;
        takeoffPlatform = currentSupport;
        float supportRight = currentSupport->getObjectRect().getMaxX();

        // Merge contiguous blocks/slopes into a single takeoff platform.
        bool extended = true;
        while (extended) {
            extended = false;
            for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
                if (!object || object->m_isDisabled || object->m_isGroupDisabled ||
                    !object->isVisible() || !isSupportObject(object)) continue;
                const auto r = object->getObjectRect();
                if (std::abs(r.getMaxY() - supportTop) > 8.f) continue;
                if (r.getMinX() <= supportRight + 2.f &&
                    r.getMaxX() > supportRight + 0.5f) {
                    supportRight = r.getMaxX();
                    extended = true;
                }
            }
        }

        edgeGap = supportRight - pr.getMaxX();
        const float measuredSpeed = static_cast<float>(
            std::abs(player->getCurrentXVelocity()));
        const float configuredSpeed = std::abs(
            player->m_playerSpeed * player->m_speedMultiplier);
        const float speed = std::max(1.f,
            std::max(measuredSpeed, configuredSpeed));
        // Measure from the cube's front edge and keep the takeoff window short.
        // The previous center-based 70-140 unit window caused very early jumps.
        const float takeoffWindow = std::clamp(
            speed * 0.35f + pr.size.width * 0.45f, 24.f, 54.f);
        if (edgeGap < -2.f || edgeGap > takeoffWindow) return false;

        // Search supports by their actual horizontal edge, not by sampling
        // at the current player's Y. Sampling with a fixed vertical tolerance
        // silently misses lower floors and confuses vertical offset with gap width.
        GameObject* nextPlatform = nullptr;
        float nearestPlatformX = 100000.f;
        for (auto* candidate : CCArrayExt<GameObject*>(m_objects)) {
            if (!candidate || candidate == currentSupport ||
                candidate->m_isDisabled || candidate->m_isGroupDisabled ||
                !candidate->isVisible() || !isSupportObject(candidate)) continue;

            const auto r = candidate->getObjectRect();
            const float gapWidth = r.getMinX() - supportRight;
            if (gapWidth < 2.f || gapWidth > 300.f) continue;
            if (r.getMinX() >= nearestPlatformX) continue;

            // Vertical difference is intentionally not used as a rejection
            // threshold: a lower platform is valid if the jump trajectory can
            // descend onto it before its side hitbox is crossed.
            // Do not reject lower platforms using a hand-written trajectory.
            // The live player's actual GD collision solver decides whether landing succeeds.
            nextPlatform = candidate;
            nearestPlatformX = r.getMinX();
        }
        if (!nextPlatform) return false;

        // Candidate reach is bounded by the scanned gap (2..300 units).
        // Avoid a second guessed distance/height rejection here: lower floors
        // remain valid targets and GD's own collision solver resolves contact.
        landingPlatform = nextPlatform;
        return true;
    }

    float jumpTriggerDistance(GameObject* obstacle) {
        if (!obstacle) return 0.f;
        const auto rect = obstacle->getObjectRect();
        const float width = rect.size.width;
        const float height = rect.size.height;
        if (isSupportObject(obstacle)) {
            return std::clamp(24.f + width * 0.16f + height * 0.08f,
                28.f, 46.f);
        }
        // Keep hazard anticipation close to the actual collision point.
        return std::clamp(38.f + width * 0.16f, 42.f, 58.f);
    }

    bool isCube(PlayerObject* player) {
        return !(player->m_isShip || player->m_isBall || player->m_isBird ||
            player->m_isDart || player->m_isRobot || player->m_isSpider ||
            player->m_isSwing);
    }

    void updateCompanion(float dt) {
        auto companion = getCompanion();
        if (!companion || companion->m_isDead || !isCube(companion)) return;

        float gap = -1.f;
        auto obstacle = findNearestObstacle(companion, gap);
        GameObject* landingPlatform = nullptr;
        GameObject* takeoffPlatform = nullptr;
        float platformEdgeGap = -1.f;
        const bool gapAhead = findGapAhead(companion, landingPlatform,
            takeoffPlatform, platformEdgeGap) &&
            takeoffPlatform != m_fields->companionLastGapPlatform;
        const bool elevatedHazardAhead = hasElevatedHazardAhead(companion);
        m_fields->companionEdgeGap = platformEdgeGap;

        const float trigger = jumpTriggerDistance(obstacle);
        // PlayerObject::pushButton starts the cube jump immediately only
        // when m_isOnGround is true. m_touchingGround alone can merely buffer
        // the press, which is too late when a spike is already close.
        const bool companionGrounded = companion->m_isOnGround ||
            companion->m_touchingGround ||
            (companion->m_collisionLogBottom &&
             companion->m_collisionLogBottom->count() > 0);
        const bool obstacleJump = companionGrounded && !elevatedHazardAhead && obstacle &&
            gap > -6.f && gap <= trigger &&
            obstacle != m_fields->companionLastHazard;
        const bool shouldJump = !elevatedHazardAhead && (obstacleJump || gapAhead);

        if (shouldJump && !m_fields->companionJumpHeld) {
            companion->pushButton(PlayerButton::Jump);
            m_fields->companionJumpHeld = true;
            m_fields->companionJumpHoldTimer = 0.f;
            m_fields->companionJumpHoldTarget = gapAhead ? 0.15f : 0.08f;
            if (obstacleJump) m_fields->companionLastHazard = obstacle;
            if (gapAhead) m_fields->companionLastGapPlatform = takeoffPlatform;
            ++m_fields->decisions;
            log::info("[AIPlayer][COMPANION] Choice=JUMP hazardGap={:.1f} edge={:.1f}",
                gap, platformEdgeGap);
        } else if (m_fields->companionJumpHeld) {
            m_fields->companionJumpHoldTimer += dt;
            if (m_fields->companionJumpHoldTimer >=
                m_fields->companionJumpHoldTarget) {
                companion->releaseButton(PlayerButton::Jump);
                m_fields->companionJumpHeld = false;
                m_fields->companionJumpHoldTimer = 0.f;
            }
        }
    }

    void aiUpdate(float dt) {
        auto player = m_player1;
        if (!player || player->m_isDead) {
            releaseJump();
            m_fields->lastGapPlatform = nullptr;
            m_fields->lastJumpHazard = nullptr;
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
            // Native m_player2 is updated by Geometry Dash's normal game loop.
            updateCompanion(dt);
        } else if (m_fields->companionPlayer) {
            removeCompanion();
        }

        if (m_fields->playForMe) {
            GameObject* landingPlatform = nullptr;
            GameObject* takeoffPlatform = nullptr;
            float platformEdgeGap = -1.f;
            const bool gapAhead = findGapAhead(player, landingPlatform,
                takeoffPlatform, platformEdgeGap) &&
                takeoffPlatform != m_fields->lastGapPlatform;
            const bool elevatedHazardAhead = hasElevatedHazardAhead(player);
            m_fields->lastEdgeGap = platformEdgeGap;
            const float trigger = jumpTriggerDistance(hazard);
            const bool playerGrounded = player->m_isOnGround || player->m_touchingGround;
            const bool obstacleJump = playerGrounded && !elevatedHazardAhead && hazard &&
                gap > -6.f &&
                gap <= trigger && hazard != m_fields->lastJumpHazard;
            const bool shouldJump = !elevatedHazardAhead && (obstacleJump || gapAhead);
            if (shouldJump && !m_fields->jumpHeld) {
                handleButton(true, 1, true);
                m_fields->jumpHeld = true;
                m_fields->jumpHoldTimer = 0.f;
                m_fields->jumpHoldTarget = gapAhead ? 0.15f : 0.08f;
                if (obstacleJump) m_fields->lastJumpHazard = hazard;
                if (gapAhead) m_fields->lastGapPlatform = takeoffPlatform;
                ++m_fields->decisions;
                log::info("[AIPlayer][DECISION] Choice=JUMP obstacleGap={:.1f} platformEdge={:.1f} trigger={:.1f}",
                    gap, platformEdgeGap, trigger);
            } else if (m_fields->jumpHeld) {
                m_fields->jumpHoldTimer += dt;
                if (m_fields->jumpHoldTimer >= m_fields->jumpHoldTarget)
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

    // Avoid PlayLayer's zero-argument virtual lifecycle hooks on Android.
    // Their ModifyDerive address resolution is the source of the startup crash.
    // Cocos automatically cancels this layer's scheduled aiUpdate on teardown.

};

$on_mod(Loaded) {
    log::info("AI Player v1.5.9 loaded. Globed-style dual death isolation and support-aware hazard decisions enabled.");
}
