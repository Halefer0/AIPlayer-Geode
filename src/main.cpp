#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <algorithm>
#include <cmath>
#include <string>

using namespace geode::prelude;

// AI Player v1.5.4
// Independent companion simulation with isolated damage handling and landing lookahead.
class $modify(AIPlayerPlayLayer, PlayLayer) {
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
        Ref<CCMenu> menu;
        Ref<CCMenuItemLabel> playForMeButton;
        Ref<CCMenuItemLabel> playWithMeButton;
        Ref<CCLabelBMFont> status;
        Ref<CCLayer> companionContainer;
        Ref<PlayerObject> companionPlayer;
        bool companionActive = false;
        bool companionFailed = false;
        bool companionJumpHeld = false;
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
        return m_fields->companionPlayer.data();
    }

    void createCompanion() {
        if (m_fields->companionActive || m_fields->companionFailed ||
            !m_player1 || !m_objectLayer) return;
        // Create the clone directly in the same object-layer coordinate space
        // as the real player. A nested child layer gives the clone a different
        // transform/coordinate origin and breaks collision queries against level objects.
        auto companion = PlayerObject::create(1, 1, this, m_objectLayer, false);
        if (!companion) {
            log::error("[AIPlayer] Could not create independent PlayerObject");
            return;
        }
        m_objectLayer->addChild(companion, 5);
        companion->copyAttributes(m_player1);
        companion->m_isLocked = false;
        companion->m_inputsLocked = false;
        companion->m_controlsDisabled = false;
        companion->m_isOnGround = m_player1->m_isOnGround;
        companion->m_touchingGround = m_player1->m_touchingGround;
        companion->m_lastPosition = companion->getPosition();
        auto p1pos = m_player1->getPosition();
        companion->setPosition({p1pos.x - 64.f, p1pos.y});
        companion->m_playEffects = false;
        companion->m_hasNoEffects = true;
        companion->setRotation(m_player1->getRotation());
        companion->setOpacity(230);
        companion->setColor({100, 220, 255});
        companion->setVisible(true);
        m_fields->companionContainer = nullptr;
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
        if (companion && companion->getParent()) {
            companion->removeFromParentAndCleanup(true);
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

        // GD's forward progress is driven by the live level update. A detached
        // PlayerObject does not reliably advance along the level by itself.
        // Follow P1's world-space X with a fixed trailing offset, while keeping
        // this clone's Y, vertical velocity, jump state and collisions separate.
        p->m_isLocked = false;
        p->m_inputsLocked = false;
        p->m_controlsDisabled = false;
        const float desiredX = m_player1->getPositionX() - 64.f;
        const float currentY = p->getPositionY();
        if (std::abs(desiredX - p->getPositionX()) > 0.01f) {
            p->m_lastPosition = p->getPosition();
            p->m_positionX = desiredX;
            p->setPosition({desiredX, currentY});
            p->setObjectRectDirty(true);
            p->setOrientedRectDirty(true);
        }
        p->m_playerSpeed = m_player1->m_playerSpeed;
        p->m_speedMultiplier = m_player1->m_speedMultiplier;
        p->m_platformerXVelocity = m_player1->m_platformerXVelocity;
        p->m_isGoingLeft = m_player1->m_isGoingLeft;
        p->m_gravityMod = m_player1->m_gravityMod;
        p->m_vehicleSize = m_player1->m_vehicleSize;
        p->m_isUpsideDown = m_player1->m_isUpsideDown;
        p->m_playEffects = false;
        p->m_hasNoEffects = true;
        // playerDestroyed changes opacity and death visuals; reassert the companion
        // tint while alive so a restarted/recreated clone cannot remain black.
        p->setColor({100, 220, 255});
        p->setOpacity(230);
        p->setVisible(true);

        // 240 Hz substeps, matching the cadence used by GD trajectory tooling.
        const float warp = std::clamp(m_gameState.m_timeWarp, 0.01f, 1.f);
        const int steps = std::clamp(
            static_cast<int>(std::lround(dt * 240.f / warp)), 1, 16);
        const float subDt = dt / static_cast<float>(steps);

        for (int i = 0; i < steps; ++i) {
            if (!p || p->m_isDead) return;
            if (p->m_collisionLogTop) p->m_collisionLogTop->removeAllObjects();
            if (p->m_collisionLogBottom) p->m_collisionLogBottom->removeAllObjects();
            if (p->m_collisionLogLeft) p->m_collisionLogLeft->removeAllObjects();
            if (p->m_collisionLogRight) p->m_collisionLogRight->removeAllObjects();

            // PlayerObject::update advances its internal actions itself.
            // Calling updateInternalActions separately double-steps them.
            p->update(subDt);
            p->updateRotation(subDt);

            // ignoreDamage=true is essential for a simulated player: it reports hazard
            // contact without calling PlayLayer::destroyPlayer (which kills P1).
            // We handle the clone's death locally below.
            const bool collisionDamage = checkCollisions(p, subDt, true) != 0;

            // Use Geometry Dash's own collision geometry only. A manual AABB
            // test here incorrectly kills the clone on spike bounding rectangles
            // that the real PlayerObject hitbox would safely clear.
            if (collisionDamage || p->m_isOutOfBounds) {
                p->playerDestroyed(true);
                p->setVisible(false);
                p->releaseButton(PlayerButton::Jump);
                m_fields->companionJumpHeld = false;
                m_fields->companionActive = false;
                m_fields->companionFailed = true;
                log::info("[AIPlayer][COMPANION] Hazard/out-of-bounds; companion stopped.");
                return;
            }
        }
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

    // Predict a real jump trajectory using the same cube physics constants as
    // Pathfinder's simulator (240 Hz, speed-dependent jump impulse/gravity).
    // This rejects platforms that look close in X/Y but would be hit from the side.
    bool predictsLanding(PlayerObject* player, GameObject* platform, float horizontalSpeed) {
        if (!player || !platform || horizontalSpeed <= 1.f) return false;
        if (platform->getType() == GameObjectType::Slope) return true;

        static constexpr float jumpVelocity[5] = {
            573.481728f, 603.7217172f, 616.681728f, 606.421728f, 606.421728f
        };
        static constexpr float gravity[5] = {
            2747.52f, 2794.1082f, 2786.4f, 2799.36f, 2799.36f
        };
        static constexpr float speeds[5] = {
            251.16008f, 311.58009f, 387.42014f, 468.00014f, 576.00020f
        };

        int speedIndex = 0;
        float bestSpeedDelta = std::abs(horizontalSpeed - speeds[0]);
        for (int i = 1; i < 5; ++i) {
            const float delta = std::abs(horizontalSpeed - speeds[i]);
            if (delta < bestSpeedDelta) {
                bestSpeedDelta = delta;
                speedIndex = i;
            }
        }

        const auto playerRect = player->getObjectRect();
        const auto platformRect = platform->getObjectRect();
        const bool upsideDown = player->m_isUpsideDown;
        const float playerHeight = playerRect.size.height;
        const float gravFoot = upsideDown ? -playerRect.getMaxY() : playerRect.getMinY();
        const float platformTop = upsideDown ? -platformRect.getMinY() : platformRect.getMaxY();
        const float platformBottom = platformTop - platformRect.size.height;
        const float impulse = jumpVelocity[speedIndex];
        const float accel = gravity[speedIndex];

        constexpr float step = 1.f / 240.f;
        constexpr float innerHalf = 4.5f; // Pathfinder's 9x9 inner block hitbox.
        constexpr float landingClip = 10.f;
        float previousFoot = gravFoot;

        for (int frame = 1; frame <= 180; ++frame) {
            const float t = frame * step;
            const float dx = horizontalSpeed * t;
            const float left = playerRect.getMinX() + dx;
            const float right = playerRect.getMaxX() + dx;
            const float foot = gravFoot + impulse * t - 0.5f * accel * t * t;
            const float center = foot + playerHeight * 0.5f;
            const bool horizontalOverlap =
                right > platformRect.getMinX() && left < platformRect.getMaxX();

            if (horizontalOverlap) {
                const bool descending = (impulse - accel * t) < 0.f;
                // Pathfinder's block solver snaps a descending cube onto the
                // top when its feet are within the 10-unit clip tolerance.
                if (descending && previousFoot >= platformTop - landingClip &&
                    foot <= platformTop + 2.f) {
                    return true;
                }

                // Match Block::collide's first test: a 9x9 inner hitbox
                // intersecting the block means a frontal collision, not a landing.
                const bool innerHitboxOverlap =
                    center - innerHalf < platformTop &&
                    center + innerHalf > platformBottom;
                if (innerHitboxOverlap) return false;

                // Once the feet and the entire player have passed below the
                // platform's underside, this platform can no longer be landed on.
                if (foot + playerHeight < platformBottom - 2.f) return false;
            }

            if (t > (2.f * impulse / accel) && !horizontalOverlap) return false;
            previousFoot = foot;
        }
        return false;
    }

    // Sample support beneath the player's CENTER. Sampling the leading edge
    // loses the platform as soon as half the Cube overhangs it, too late to jump.
    bool findGapAhead(PlayerObject* player, GameObject*& landingPlatform,
        float& edgeGap) {
        landingPlatform = nullptr;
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
            std::max(measuredSpeed, configuredSpeed * 0.20f));
        // Measure from the cube's front edge and keep the takeoff window short.
        // The previous center-based 70-140 unit window caused very early jumps.
        const float takeoffWindow = std::clamp(
            speed * 0.35f + pr.size.width * 0.45f, 24.f, 54.f);
        if (edgeGap < -2.f || edgeGap > takeoffWindow) return false;

        bool gapOpened = false;
        GameObject* nextPlatform = nullptr;
        GameObject* lastRejectedCandidate = nullptr;
        const float trajectoryMeasuredSpeed = static_cast<float>(
            std::abs(player->getCurrentXVelocity()));
        const float trajectoryConfiguredSpeed = std::abs(
            player->m_playerSpeed * player->m_speedMultiplier);
        const float predictionSpeed = std::max(1.f,
            std::max(trajectoryMeasuredSpeed, trajectoryConfiguredSpeed * 0.20f));

        for (float x = supportRight + 2.f; x <= supportRight + 300.f; x += 2.f) {
            GameObject* candidate = nullptr;
            if (!supportAt(x, candidate, 140.f)) {
                gapOpened = true;
                continue;
            }

            const auto r = candidate->getObjectRect();
            const float verticalDelta = r.getMaxY() - footY;
            if (verticalDelta < -24.f) {
                gapOpened = true;
                continue;
            }
            if (!gapOpened) continue;
            if (candidate == lastRejectedCandidate) continue;

            const float gapWidth = r.getMinX() - supportRight;
            if (verticalDelta > 120.f || gapWidth < 2.f || gapWidth > 300.f)
                continue;

            // Do not infer reachability from nearby floor geometry. Run a
            // 240 Hz cube jump prediction and require a top landing before
            // the 9x9 inner hitbox can intersect the platform's side.
            if (!predictsLanding(player, candidate, predictionSpeed)) {
                lastRejectedCandidate = candidate;
                continue;
            }

            nextPlatform = candidate;
            break;
        }
        if (!nextPlatform) return false;

        const float landingDistance =
            nextPlatform->getObjectRect().getMinX() - pr.getMaxX();
        const float maxReach = std::clamp(
            speed * 2.00f + pr.size.width * 3.0f, 120.f, 240.f);
        if (landingDistance > maxReach) return false;

        // Look one platform ahead before committing to a jump. If the target
        // landing area contains a spike but a lower solid platform safely
        // supports that same X position, drop to the lower route instead of
        // jumping directly into the spike.
        const auto nextRect = nextPlatform->getObjectRect();
        bool hazardAtLanding = false;
        float hazardX = nextRect.getMinX() + 24.f;
        for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
            if (!object || object->m_isDisabled || object->m_isGroupDisabled ||
                !object->isVisible() || !isHazardObject(object)) continue;
            const auto hr = object->getObjectRect();
            if (hr.getMaxX() < nextRect.getMinX() - 8.f ||
                hr.getMinX() > nextRect.getMinX() + 112.f) continue;
            if (hr.getMaxY() < nextRect.getMaxY() - 12.f ||
                hr.getMinY() > nextRect.getMaxY() + pr.size.height + 12.f) continue;
            hazardAtLanding = true;
            hazardX = (hr.getMinX() + hr.getMaxX()) * 0.5f;
            break;
        }
        if (hazardAtLanding) {
            bool lowerSafeFloor = false;
            for (auto* object : CCArrayExt<GameObject*>(m_objects)) {
                if (!object || object->m_isDisabled || object->m_isGroupDisabled ||
                    !object->isVisible() || !isSupportObject(object)) continue;
                const auto r = object->getObjectRect();
                if (hazardX < r.getMinX() - 1.f || hazardX > r.getMaxX() + 1.f)
                    continue;
                const float drop = footY - r.getMaxY();
                const float approach = r.getMinX() - pr.getMaxX();
                const float currentSpeed = std::abs(
                    static_cast<float>(player->getCurrentXVelocity()));
                const float baseSpeed = std::abs(static_cast<float>(
                    player->m_playerSpeed * player->m_speedMultiplier)) * 0.20f;
                const float speedForLanding = std::max(1.f,
                    std::max(currentSpeed, baseSpeed));
                // Reject a floor whose near wall is reached before the player can descend.
                const float minimumApproach = pr.size.width + 12.f +
                    std::sqrt(std::max(0.f, drop)) * 3.f;
                const float maximumApproach = speedForLanding * 2.2f +
                    pr.size.width * 2.f;
                const bool enoughRunway = approach >= minimumApproach &&
                    approach <= maximumApproach;
                const bool enoughPlatform = r.getMaxX() - hazardX >=
                    pr.size.width * 0.5f;
                if (drop > 24.f && drop <= 180.f &&
                    enoughRunway && enoughPlatform) {
                    lowerSafeFloor = true;
                    break;
                }
            }
            if (lowerSafeFloor) return false;
        }

        // A reachable platform below the current one is a drop, not a gap
        // that needs a jump. Avoid unnecessary takeoffs toward raised hazards.
        const float landingHeightDelta = nextRect.getMaxY() - footY;
        if (landingHeightDelta < -24.f) return false;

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
        float platformEdgeGap = -1.f;
        const bool gapAhead = findGapAhead(companion, landingPlatform, platformEdgeGap) &&
            landingPlatform != m_fields->companionLastGapPlatform;
        m_fields->companionEdgeGap = platformEdgeGap;

        const float trigger = jumpTriggerDistance(obstacle);
        // PlayerObject::pushButton starts the cube jump immediately only
        // when m_isOnGround is true. m_touchingGround alone can merely buffer
        // the press, which is too late when a spike is already close.
        const bool companionGrounded = companion->m_isOnGround;
        const bool obstacleJump = companionGrounded && obstacle &&
            gap > -6.f && gap <= trigger &&
            obstacle != m_fields->companionLastHazard;
        const bool shouldJump = obstacleJump || gapAhead;

        if (shouldJump && !m_fields->companionJumpHeld) {
            companion->pushButton(PlayerButton::Jump);
            m_fields->companionJumpHeld = true;
            m_fields->companionJumpHoldTimer = 0.f;
            m_fields->companionJumpHoldTarget = gapAhead ? 0.15f : 0.08f;
            if (obstacleJump) m_fields->companionLastHazard = obstacle;
            if (gapAhead) m_fields->companionLastGapPlatform = landingPlatform;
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
            // Queue the companion's own decision before its next physics step.
            updateCompanion(dt);
            stepCompanion(dt);
        } else if (m_fields->companionPlayer) {
            removeCompanion();
        }

        if (m_fields->playForMe) {
            GameObject* landingPlatform = nullptr;
            float platformEdgeGap = -1.f;
            const bool gapAhead = findGapAhead(player, landingPlatform, platformEdgeGap) &&
                landingPlatform != m_fields->lastGapPlatform;
            m_fields->lastEdgeGap = platformEdgeGap;
            const float trigger = jumpTriggerDistance(hazard);
            const bool playerGrounded = player->m_isOnGround || player->m_touchingGround;
            const bool obstacleJump = playerGrounded && hazard &&
                gap > -6.f &&
                gap <= trigger && hazard != m_fields->lastJumpHazard;
            const bool shouldJump = obstacleJump || gapAhead;
            if (shouldJump && !m_fields->jumpHeld) {
                handleButton(true, 1, true);
                m_fields->jumpHeld = true;
                m_fields->jumpHoldTimer = 0.f;
                m_fields->jumpHoldTarget = gapAhead ? 0.15f : 0.08f;
                if (obstacleJump) m_fields->lastJumpHazard = hazard;
                if (gapAhead) m_fields->lastGapPlatform = landingPlatform;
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
    log::info("AI Player v1.5.4 loaded. Uses Pathfinder-style 240 Hz jump and collision prediction.");
}
