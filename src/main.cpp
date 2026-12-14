#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/GameObject.hpp>
#include <Geode/modify/EffectGameObject.hpp>
#include "Simulator.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace geode::prelude;

// AI Player v2.4.0
// Branch-isolated runtime collision simulation and an independently ticked companion PlayerObject.
class AIPlayerPlayLayer;
static AIPlayerPlayLayer* g_aiPlayerLayer = nullptr;
static bool g_companionStepActive = false;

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
        Ref<CCLayer> simulatorContainer;
        Ref<PlayerObject> simulatorPlayer;
        float simulationCooldown = 0.f;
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
        int pendingMainJumpTicks = -1;
        float pendingCompanionJumpSeconds = -1.f;
        int pendingCompanionJumpDelayTicks = 0;
        int mainJumpHoldTicks = 0;
        GameObject* lastGapPlatform = nullptr;
        GameObject* companionLastGapPlatform = nullptr;
        AIPlayerPlayLayer* owner = nullptr;
        ~Fields() { if (owner && g_aiPlayerLayer == owner) g_aiPlayerLayer = nullptr; }
    };

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) return false;
        g_aiPlayerLayer = this;
        m_fields->owner = this;

        auto simContainer = CCLayer::create();
        simContainer->setVisible(false);
        m_objectLayer->addChild(simContainer);
        auto sim = PlayerObject::create(1, 1, this, simContainer, true);
        if (!sim) return false;
        sim->setVisible(false);
        simContainer->addChild(sim);
        m_fields->simulatorContainer = simContainer;
        m_fields->simulatorPlayer = sim;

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
        m_fields->mainJumpHoldTicks = 0;
        m_fields->pendingMainJumpTicks = -1;
        m_fields->jumpHoldTarget = 0.08f;
    }

    PlayerObject* getCompanion() {
        return m_fields->companionActive ? m_fields->companionPlayer.data() : nullptr;
    }

    bool isCompanionPlayer(PlayerObject* player) {
        return player && player == m_fields->companionPlayer.data();
    }

    void createCompanion() {
        if (m_fields->companionActive || !m_fields->playWithMe || !m_player1) return;

        auto container = CCLayer::create();
        if (!container) return;
        container->setVisible(true);
        m_objectLayer->addChild(container);

        auto companion = PlayerObject::create(1, 1, this, container, true);
        if (!companion) {
            container->removeFromParentAndCleanup(true);
            log::error("[AIPlayer] Could not create independent companion PlayerObject");
            return;
        }
        container->addChild(companion);
        companion->copyAttributes(m_player1);
        const auto p = m_player1->getPosition();
        companion->setPosition({p.x - 48.f, p.y});
        companion->m_lastPosition = companion->getPosition();
        companion->m_isOnGround = m_player1->m_isOnGround;
        companion->m_touchingGround = m_player1->m_touchingGround;
        companion->m_inputsLocked = false;
        companion->m_controlsDisabled = false;
        companion->m_isLocked = false;
        companion->m_playEffects = false;
        companion->m_hasNoEffects = true;
        // PlayerObject is a composite sprite: cascade the tint so the
        // icon/vehicle/glow child sprites do not remain black after copyAttributes.
        companion->setCascadeColorEnabled(true);
        companion->setCascadeOpacityEnabled(true);
        // PlayerObject::update restores these originals every physics tick;
        // setting only the node tint is immediately overwritten (often to black).
        companion->m_originalMainColor = {100, 220, 255};
        companion->m_originalSecondColor = {65, 150, 255};
        companion->setColor({100, 220, 255});
        companion->setSecondColor({65, 150, 255});
        companion->setOpacity(230);
        companion->setVisible(true);

        m_fields->companionContainer = container;
        m_fields->companionPlayer = companion;
        m_fields->companionActive = true;
        m_fields->companionFailed = false;
        m_fields->companionJumpHeld = false;
        m_fields->companionLastHazard = nullptr;
        m_fields->companionDeathObject = nullptr;
        m_fields->companionLastGapPlatform = nullptr;
        log::info("[AIPlayer] Independent companion created; native dual mode untouched");
    }

    void removeCompanion() {
        auto companion = m_fields->companionPlayer.data();
        if (companion && m_fields->companionJumpHeld)
            companion->releaseButton(PlayerButton::Jump);
        m_fields->companionJumpHeld = false;
        m_fields->companionActive = false;
        m_fields->companionFailed = false;
        if (auto container = m_fields->companionContainer.data())
            container->removeFromParentAndCleanup(true);
        m_fields->companionPlayer = nullptr;
        m_fields->companionContainer = nullptr;
        m_fields->companionLastHazard = nullptr;
        m_fields->companionDeathObject = nullptr;
        m_fields->companionLastGapPlatform = nullptr;
    }

    $override
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        if (pib::Simulator::get().isSimPlayer(player)) {
            pib::Simulator::get().markDead();
            return;
        }
        if (m_fields->playWithMe && isCompanionPlayer(player)) {
            player->releaseButton(PlayerButton::Jump);
            player->setVisible(false);
            player->m_isDead = true;
            m_fields->companionJumpHeld = false;
            log::info("[AIPlayer][COMPANION] Independent companion death isolated");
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

    bool simulationRecommendsJump(PlayerObject* player, int& delayTicks) {
        auto sim = m_fields->simulatorPlayer.data();
        delayTicks = 0;
        if (!player || !sim) return false;

        // Copy the proven landing test used by predictive input-buffer mods:
        // a trajectory is safe only after the ghost has been airborne for at
        // least 6 physics ticks and then remains grounded for 3 consecutive
        // ticks. A player that never leaves the floor is also already safe.
        // This avoids treating a lower, reachable platform as a "fall" merely
        // because its final Y is below the starting Y.
        pib::SimRequest baseline;
        baseline.source = player;
        baseline.horizon = 240;
        baseline.stopOnLanding = true;
        baseline.fullHorizon = true;
        baseline.stopOnNewOrb = false;
        const auto baseResult = pib::Simulator::get().run(this, sim, baseline);

        if (baseResult.outcome == pib::SimOutcome::Survived) {
            // The no-input path survived the complete horizon. Do not jump
            // merely because a candidate can also survive.
            log::info("[AIPlayer][SIM] no jump: no-input path survived full horizon");
            return false;
        }

        // Died/Fell means a jump is needed. Unknown is not proof of safety:
        // still test candidate jumps, because a candidate may clear the
        // immediate hazard and reach a confirmed landing before that unknown
        // interaction becomes relevant. Candidate branches stop at landing.
        const float tickSeconds = std::max(0.0001f, pib::Simulator::get().tickDelta() / 60.f);
        // Match the real 55 ms jump hold. Four simulator ticks were only ~16.7 ms
        // at 240 Hz and produced a much shorter, physically different jump.
        const int holdTicks = std::clamp(static_cast<int>(std::ceil(0.055f / tickSeconds)), 1, 32);
        log::info("[AIPlayer][SIM] baseline={} holdTicks={} tickSeconds={:.5f} start=({:.2f},{:.2f}) end=({:.2f},{:.2f})",
            static_cast<int>(baseResult.outcome), holdTicks, tickSeconds,
            player->getPositionX(), player->getPositionY(),
            pib::Simulator::get().finalX(), pib::Simulator::get().finalY());

        int actedCandidates = 0;
        int survivedCandidates = 0;
        int unknownCandidates = 0;
        int diedCandidates = 0;
        int fellCandidates = 0;
        for (int delay = 0; delay <= 24; ++delay) {
            pib::SimRequest candidate;
            candidate.source = player;
            candidate.inputs.push_back({delay, true});
            candidate.inputs.push_back({delay + holdTicks, false});
            candidate.evaluatedTick = delay;
            candidate.actWindow = 8;
            candidate.horizon = 240;
            candidate.stopOnLanding = true;
            // Evaluate the maneuver itself, not unrelated hazards after landing.
            // The baseline above still checks the entire 240-tick horizon.
            candidate.fullHorizon = false;
            candidate.stopOnNewOrb = false;

            const auto result = pib::Simulator::get().run(this, sim, candidate);
            if (result.acted) ++actedCandidates;
            if (result.outcome == pib::SimOutcome::Survived) ++survivedCandidates;
            else if (result.outcome == pib::SimOutcome::Unknown) ++unknownCandidates;
            else if (result.outcome == pib::SimOutcome::Died) ++diedCandidates;
            else if (result.outcome == pib::SimOutcome::Fell) ++fellCandidates;
            if (result.outcome == pib::SimOutcome::Survived && result.acted) {
                delayTicks = delay;
                log::info("[AIPlayer][SIM] ACCEPT delay={} outcome={} acted={} end=({:.2f},{:.2f})",
                    delay, static_cast<int>(result.outcome), result.acted,
                    pib::Simulator::get().finalX(), pib::Simulator::get().finalY());
                return true;
            }
        }

        log::warn("[AIPlayer][SIM] REJECT candidates: baseline={} acted={}/25 survived={}/25 unknown={} died={} fell={}",
            static_cast<int>(baseResult.outcome), actedCandidates, survivedCandidates,
            unknownCandidates, diedCandidates, fellCandidates);
        return false;
    }

    bool groundedForDecision(PlayerObject* player) {
        return player && (player->m_isOnGround || player->m_touchingGround ||
            (player->m_collisionLogBottom && player->m_collisionLogBottom->count() > 0));
    }

    void updateCompanion(float dt) {
        auto companion = getCompanion();
        if (!companion || companion->m_isDead || !isCube(companion)) return;

        // Decision is made exclusively by the ghost-player simulation.
        // Do not gate it on manually detected spikes/platform edges: those
        // geometric filters were the source of missed hazards and gaps.
        const float gap = -1.f;
        const float edge = -1.f;
        m_fields->companionEdgeGap = edge;
        // updateCompanion is called by the Cocos scheduler, whose dt is
        // already seconds. Do not divide by 60: that kept Jump held ~60x too long.
        const float frameSeconds = dt;

        if (m_fields->pendingCompanionJumpSeconds >= 0.f) {
            m_fields->pendingCompanionJumpSeconds -= frameSeconds;
            if (m_fields->pendingCompanionJumpSeconds <= 0.f) {
                m_fields->pendingCompanionJumpSeconds = -1.f;
                if (groundedForDecision(companion)) {
                    companion->pushButton(PlayerButton::Jump);
                    m_fields->companionJumpHeld = true;
                    m_fields->companionJumpHoldTimer = 0.f;
                    ++m_fields->decisions;
                    log::info("[AIPlayer][COMPANION] delayed simulated jump executed");
                }
            }
            // A queued jump owns this decision window. Never enqueue a second
            // press while the first one is waiting for its scheduled tick.
            if (m_fields->pendingCompanionJumpSeconds >= 0.f) return;
        }

        if (m_fields->companionJumpHeld) {
            m_fields->companionJumpHoldTimer += frameSeconds;
            if (m_fields->companionJumpHoldTimer >= 0.055f) {
                companion->releaseButton(PlayerButton::Jump);
                m_fields->companionJumpHeld = false;
                m_fields->companionJumpHoldTimer = 0.f;
            }
            return;
        }

        const bool grounded = groundedForDecision(companion);
        if (!grounded || m_fields->simulationCooldown > 0.f) return;

        // The simulator checks the entire near-future path, so every spike
        // and gap is evaluated by actual GD physics rather than object-distance
        // heuristics. Throttle idle checks to keep mobile performance stable.
        m_fields->simulationCooldown = 0.20f;
        int delayTicks = 0;
        if (simulationRecommendsJump(companion, delayTicks)) {
            m_fields->pendingCompanionJumpDelayTicks = delayTicks;
            m_fields->pendingCompanionJumpSeconds =
                static_cast<float>(delayTicks) * pib::Simulator::get().tickDelta() / 60.f;
            log::info("[AIPlayer][COMPANION] SIMULATION Choice=JUMP delay={} (full-path survival)",
                delayTicks);
        }
    }

    void tickCompanion(float dt) {
        auto companion = getCompanion();
        if (!companion || companion->m_isDead || !m_fields->playWithMe ||
            pib::Simulator::get().active()) return;

        g_companionStepActive = true;
        // Keep the companion in the same advancing world lane, trailing P1
        // by a fixed offset while preserving its independent vertical physics.
        if (m_player1) {
            auto pos = companion->getPosition();
            pos.x = m_player1->getPositionX() - 48.f;
            companion->setPosition(pos);
            companion->m_lastPosition.x = pos.x;
        }
        companion->m_totalTime += dt / 60.0;
        companion->resetTouchedRings(false);
        if (companion->m_collisionLogTop) companion->m_collisionLogTop->removeAllObjects();
        if (companion->m_collisionLogBottom) companion->m_collisionLogBottom->removeAllObjects();
        if (companion->m_collisionLogLeft) companion->m_collisionLogLeft->removeAllObjects();
        if (companion->m_collisionLogRight) companion->m_collisionLogRight->removeAllObjects();
        companion->m_prevCollisionBottom = companion->m_lastCollisionBottom;
        companion->m_prevCollisionTop = companion->m_lastCollisionTop;
        companion->m_lastCollisionBottom = -1;
        companion->m_lastCollisionTop = -1;
        companion->m_lastCollisionLeft = -1;
        companion->m_lastCollisionRight = -1;
        companion->updateInternalActions(dt);
        companion->update(dt);
        this->checkCollisions(companion, dt, false);
        if (!companion->m_isDead) {
            companion->m_unkUnused3 = companion->getRotation();
            companion->updateRotation(dt);
            companion->m_shipRotation = companion->getPosition();
        }
        g_companionStepActive = false;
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

        m_fields->simulationCooldown = std::max(0.f, m_fields->simulationCooldown - dt);
        if (!isCube(player)) {
            releaseJump();
            if (m_fields->status) m_fields->status->setString("AI | CUBE MODE ONLY");
            return;
        }

        float gap = -1.f;
        auto obstacle = findNearestObstacle(player, gap);
        m_fields->nearestGap = gap;

        if (m_fields->playWithMe) {
            auto companion = getCompanion();
            if (companion && companion->m_isDead) {
                removeCompanion();
                companion = nullptr;
            }
            if (!companion) createCompanion();
            updateCompanion(dt);
        } else if (m_fields->companionPlayer) {
            removeCompanion();
        }

        if (m_fields->playForMe) {
            GameObject* landing = nullptr;
            GameObject* takeoff = nullptr;
            float edge = -1.f;
            m_fields->lastEdgeGap = edge;

            // Jump timing is consumed by onPrimaryPhysicsTick(), not this
            // frame-rate scheduler. A 240 Hz delay must never be rounded to
            // the next 60 Hz Cocos callback.
            if (!m_fields->jumpHeld && m_fields->pendingMainJumpTicks < 0) {
                if (groundedForDecision(player) &&
                    m_fields->simulationCooldown <= 0.f) {
                    m_fields->simulationCooldown = 0.20f;
                    int delayTicks = 0;
                    if (simulationRecommendsJump(player, delayTicks)) {
                        m_fields->pendingMainJumpTicks = delayTicks;
                        log::info("[AIPlayer][DECISION] Runtime simulation Choice=JUMP delay={} physics ticks",
                            delayTicks);
                    }
                }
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
    // Called immediately after the primary player's physics update, preserving
    // the game's own tick cadence for the independent companion.
    void onPrimaryPhysicsTick(float dt) {
        // Deliver the main player's queued jump on the actual GD physics tick.
        // The old seconds-based Cocos timer quantized 1..3 tick delays into a
        // whole rendered frame and frequently missed the takeoff window.
        auto player = m_player1;
        if (m_fields->playForMe && player && !player->m_isDead) {
            bool startedJumpThisTick = false;
            if (m_fields->pendingMainJumpTicks >= 0) {
                if (m_fields->pendingMainJumpTicks > 0) {
                    --m_fields->pendingMainJumpTicks;
                } else {
                    m_fields->pendingMainJumpTicks = -1;
                    if (groundedForDecision(player)) {
                        handleButton(true, 1, true);
                        m_fields->jumpHeld = true;
                        m_fields->mainJumpHoldTicks = 0;
                        startedJumpThisTick = true;
                        ++m_fields->decisions;
                        log::info("[AIPlayer][DECISION] physics-tick jump executed");
                    } else {
                        log::warn("[AIPlayer][DECISION] queued jump expired: player was no longer grounded");
                    }
                }
            }

            if (m_fields->jumpHeld && !startedJumpThisTick) {
                ++m_fields->mainJumpHoldTicks;
                const float tickSeconds = std::max(0.0001f, dt / 60.f);
                const int requiredTicks = std::max(1,
                    static_cast<int>(std::ceil(0.055f / tickSeconds)));
                if (m_fields->mainJumpHoldTicks >= requiredTicks) releaseJump();
            }
        }
        if (m_fields->playWithMe) tickCompanion(dt);
    }

    // Avoid PlayLayer's zero-argument virtual lifecycle hooks on Android.
    // Cocos automatically cancels this layer's scheduled aiUpdate on teardown.
};

class $modify(AIPlayerPhysicsLayer, GJBaseGameLayer) {
    void collisionCheckObjects(PlayerObject* player, std::vector<GameObject*>* objects,
        int count, float dt) {
        auto& sim = pib::Simulator::get();
        const bool companion = g_aiPlayerLayer && g_aiPlayerLayer->isCompanionPlayer(player);
        if ((!sim.isSimPlayer(player) && !companion) || !objects)
            return GJBaseGameLayer::collisionCheckObjects(player, objects, count, dt);

        std::vector<GameObject*> filtered;
        if (companion) {
            const auto limit = std::min<size_t>(
                static_cast<size_t>(std::max(count, 0)), objects->size());
            filtered.reserve(limit);
            for (size_t i = 0; i < limit; ++i) {
                auto* object = (*objects)[i];
                if (!object) continue;
                const auto type = object->m_objectType;
                if (type == GameObjectType::Solid ||
                    type == GameObjectType::Hazard ||
                    type == GameObjectType::AnimatedHazard ||
                    type == GameObjectType::Slope) {
                    filtered.push_back(object);
                }
            }
        } else {
            sim.filterObjects(player, *objects, count, filtered);
        }
        GJBaseGameLayer::collisionCheckObjects(player, &filtered,
            static_cast<int>(filtered.size()), dt);
    }

    void flipGravity(PlayerObject* player, bool flip, bool noEffects) {
        if (pib::Simulator::get().isSimPlayer(player) ||
            (g_aiPlayerLayer && g_aiPlayerLayer->isCompanionPlayer(player))) {
            player->flipGravity(flip, true);
            return;
        }
        GJBaseGameLayer::flipGravity(player, flip, noEffects);
    }
};

class $modify(AIPlayerPhysicsObject, PlayerObject) {
    void update(float dt) {
        PlayerObject::update(dt);
        if (g_aiPlayerLayer && this == g_aiPlayerLayer->m_player1) {
            pib::Simulator::get().recordTickDelta(dt);
            g_aiPlayerLayer->onPrimaryPhysicsTick(dt);
        }
    }

    void playSpiderDashEffect(CCPoint from, CCPoint to) {
        if (pib::Simulator::get().isSimPlayer(this)) return;
        PlayerObject::playSpiderDashEffect(from, to);
    }

    void incrementJumps() {
        if (pib::Simulator::get().isSimPlayer(this)) return;
        PlayerObject::incrementJumps();
    }
};

class $modify(AIPlayerPhysicsGameObject, GameObject) {
    void playShineEffect() {
        if (pib::Simulator::get().active()) return;
        GameObject::playShineEffect();
    }
};

class $modify(AIPlayerPhysicsEffect, EffectGameObject) {
    void triggerObject(GJBaseGameLayer* layer, int uniqueID,
        std::vector<int> const* remapKeys) {
        if (pib::Simulator::get().active() || g_companionStepActive) return;
        EffectGameObject::triggerObject(layer, uniqueID, remapKeys);
    }
};

$on_mod(Loaded) {
    log::info("AI Player v2.4.0 loaded. Jump commands are scheduled and held on real physics ticks.");
}
