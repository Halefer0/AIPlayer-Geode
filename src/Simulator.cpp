#include "Simulator.hpp"

#include <Geode/Geode.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_set>

using namespace geode::prelude;

namespace pib {
    namespace {
        struct ObjectSnapshot {
            GameObject* object = nullptr;
            bool isActivated = false;
            EffectGameObject* effect = nullptr;
            bool activated = false;
            bool activatedByPlayer1 = false;
            bool activatedByPlayer2 = false;
            bool animationTriggered = false;
        };

        // A simulation may activate pads/rings while using the real collision
        // pipeline. Restore those shared level objects before the next branch.
        std::vector<ObjectSnapshot> s_objectSnapshots;
        std::unordered_set<GameObject*> s_snapshottedObjects;

        void snapshotObject(GameObject* object) {
            if (!object || !s_snapshottedObjects.insert(object).second) return;
            ObjectSnapshot snapshot;
            snapshot.object = object;
            snapshot.isActivated = object->m_isActivated;
            if (auto* effect = typeinfo_cast<EffectGameObject*>(object)) {
                snapshot.effect = effect;
                snapshot.activated = effect->m_activated;
                snapshot.activatedByPlayer1 = effect->m_activatedByPlayer1;
                snapshot.activatedByPlayer2 = effect->m_activatedByPlayer2;
                snapshot.animationTriggered = effect->m_animationTriggered;
            }
            s_objectSnapshots.push_back(snapshot);
        }

        void restoreObjects() {
            for (auto const& snapshot : s_objectSnapshots) {
                if (!snapshot.object) continue;
                snapshot.object->m_isActivated = snapshot.isActivated;
                if (snapshot.effect) {
                    snapshot.effect->m_activated = snapshot.activated;
                    snapshot.effect->m_activatedByPlayer1 = snapshot.activatedByPlayer1;
                    snapshot.effect->m_activatedByPlayer2 = snapshot.activatedByPlayer2;
                    snapshot.effect->m_animationTriggered = snapshot.animationTriggered;
                }
            }
            s_objectSnapshots.clear();
            s_snapshottedObjects.clear();
        }
        // Objects the simulation runs through GD's normal collision code.
        bool isSimulated(GameObjectType type) {
            switch (type) {
                case GameObjectType::Solid:
                case GameObjectType::Hazard:
                case GameObjectType::AnimatedHazard:
                case GameObjectType::Slope:
                case GameObjectType::CollisionObject:
                // Pads and orbs: activation is tracked per player, so the hidden
                // player can use them without consuming them for the real one.
                case GameObjectType::YellowJumpPad:
                case GameObjectType::PinkJumpPad:
                case GameObjectType::GravityPad:
                case GameObjectType::RedJumpPad:
                case GameObjectType::SpiderPad:
                case GameObjectType::YellowJumpRing:
                case GameObjectType::PinkJumpRing:
                case GameObjectType::GravityRing:
                case GameObjectType::GreenRing:
                case GameObjectType::DropRing:
                case GameObjectType::RedJumpRing:
                case GameObjectType::DashRing:
                case GameObjectType::GravityDashRing:
                case GameObjectType::SpiderOrb:
                // Gravity and size portals only change the player itself.
                case GameObjectType::InverseGravityPortal:
                case GameObjectType::NormalGravityPortal:
                case GameObjectType::GravityTogglePortal:
                case GameObjectType::RegularSizePortal:
                case GameObjectType::MiniSizePortal:
                    return true;
                default:
                    return false;
            }
        }

        // Objects whose effect reaches beyond the player (camera, dual mode,
        // teleports, mirroring, speed). Touching one ends the run as Unknown.
        bool endsSimulation(GameObjectType type) {
            switch (type) {
                case GameObjectType::Breakable:
                case GameObjectType::ShipPortal:
                case GameObjectType::CubePortal:
                case GameObjectType::BallPortal:
                case GameObjectType::UfoPortal:
                case GameObjectType::WavePortal:
                case GameObjectType::RobotPortal:
                case GameObjectType::SpiderPortal:
                case GameObjectType::SwingPortal:
                case GameObjectType::InverseMirrorPortal:
                case GameObjectType::NormalMirrorPortal:
                case GameObjectType::DualPortal:
                case GameObjectType::SoloPortal:
                case GameObjectType::TeleportPortal:
                case GameObjectType::TeleportOrb:
                case GameObjectType::Modifier:
                case GameObjectType::Special:
                    return true;
                default:
                    return false;
            }
        }
    }

    Simulator& Simulator::get() {
        static Simulator instance;
        return instance;
    }

    void Simulator::filterObjects(PlayerObject* player, std::vector<GameObject*> const& objects, int count,
        std::vector<GameObject*>& out)
    {
        out.clear();
        auto limit = std::min<size_t>(static_cast<size_t>(std::max(count, 0)), objects.size());
        auto playerRect = player->getObjectRect();
        for (size_t i = 0; i < limit; ++i) {
            auto object = objects[i];
            if (!object) continue;
            auto type = object->m_objectType;
            if (isSimulated(type)) {
                // Snapshot before GD's collision code can activate an object.
                // This mirrors Afterflow's branch-isolation rule: each candidate
                // starts from the same level-object state.
                snapshotObject(object);
                out.push_back(object);
            }
            else if (endsSimulation(type) && playerRect.intersectsRect(object->getObjectRect())) {
                m_unknown = true;
            }
        }
    }

    void Simulator::cloneFrom(PlayerObject* src) {
        auto dst = m_player;
        // Gamemode, gravity, size, speed, position and y-velocity, applied the
        // way GD does it for dual spawns (no effects).
        dst->copyAttributes(src);
        // Everything else the physics reads.
#include "generated/PlayerStateCopy.inc"
        // These four 2.2091 fields are explicitly copied by Afterflow as well;
        // leaving them stale makes later branches inherit a previous trajectory.
        dst->m_width = src->m_width;
        dst->m_height = src->m_height;
        dst->m_lastPosition = src->m_lastPosition;
        dst->m_pendingCheckpoint = src->m_pendingCheckpoint;
        dst->setScale(src->getScale());
        dst->setContentSize(src->getContentSize());
        dst->m_touchingRings->removeAllObjects();
        if (src->m_touchingRings) {
            dst->m_touchingRings->addObjectsFromArray(src->m_touchingRings);
        }
        dst->setPosition(src->getPosition());
        dst->setRotation(src->getRotation());
    }

    // One physics tick for one player, in the order GJBaseGameLayer::update
    // runs it in 2.2091 (input has already been applied by the caller).
    void Simulator::step() {
        auto p = m_player;
        float dt = m_tickDelta;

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
        // Match Afterflow's proven ghost tick order: player physics and rotation
        // advance first, then the real GD collision pipeline resolves contacts.
        p->update(dt);
        p->updateRotation(dt);
        p->m_unkUnused3 = p->getRotation();
        p->m_shipRotation = p->getPosition();
        m_layer->checkCollisions(p, dt, false);
    }

    SimResult Simulator::run(GJBaseGameLayer* layer, PlayerObject* simPlayer, SimRequest const& request) {
        SimResult result;
        if (!layer || !simPlayer || !request.source) return result;

        m_layer = layer;
        m_player = simPlayer;
        m_dead = false;
        m_unknown = false;
        // A previous interrupted/unknown run must never leak object snapshots
        // into this branch. Restore first, then collect a fresh branch snapshot.
        restoreObjects();

        // Orbs the player is already touching; reaching any other one ends
        // the run, because what happens next depends on the next click.
        std::vector<CCObject*> startingOrbs;
        if (auto rings = request.source->m_touchingRings) {
            for (unsigned i = 0; i < rings->count(); ++i) startingOrbs.push_back(rings->objectAtIndex(i));
        }

        this->cloneFrom(request.source);

        result.outcome = SimOutcome::Survived;
        int airTicks = 0;
        int groundTicks = 0;
        bool leftGround = false;
        int teleportTick = -1;
        size_t nextInput = 0;
        for (int tick = 0; tick < request.horizon; ++tick) {
            while (nextInput < request.inputs.size() && request.inputs[nextInput].tick <= tick) {
                if (request.inputs[nextInput].down) simPlayer->pushButton(PlayerButton::Jump);
                else simPlayer->releaseButton(PlayerButton::Jump);
                ++nextInput;
            }

            const auto prevY = simPlayer->getPositionY();
            const auto prevVelocity = simPlayer->m_yVelocity;
            const auto prevUpsideDown = simPlayer->m_isUpsideDown;
            const auto prevDashing = simPlayer->m_isDashing;
            const bool wasGrounded = simPlayer->m_isOnGround || simPlayer->m_touchingGround;

            this->step();

            if (m_dead || simPlayer->m_isDead) {
                result.outcome = SimOutcome::Died;
                break;
            }
            if (m_unknown) {
                result.outcome = SimOutcome::Unknown;
                break;
            }
            if (tick < request.evaluatedTick) continue;

            // No fall or jump moves the player this far in one tick; only a
            // teleport does.
            bool teleported = std::abs(simPlayer->getPositionY() - prevY) > 10.f;
            if (teleported && teleportTick < 0) teleportTick = tick;

            // A jump, orb, flip, dash or spider teleport changes velocity or
            // position far more in one tick than gravity can.
            // At 240 Hz, a real jump's per-tick velocity delta can be
            // smaller than 2 units. The old threshold rejected valid jumps.
            // Detect actual takeoff and upward movement instead.
            const bool tookOff = wasGrounded && !simPlayer->m_isOnGround;
            const bool movedUp = simPlayer->getPositionY() > prevY + 0.05f;
            const bool gainedUpwardVelocity = simPlayer->m_yVelocity > prevVelocity + 0.05f;
            if (tick <= request.evaluatedTick + request.actWindow && (
                tookOff || movedUp || gainedUpwardVelocity || teleported ||
                simPlayer->m_isUpsideDown != prevUpsideDown ||
                (simPlayer->m_isDashing && !prevDashing)))
            {
                result.acted = true;
            }

            if (request.stopOnNewOrb && tick > request.evaluatedTick) {
                bool newOrb = false;
                auto rings = simPlayer->m_touchingRings;
                for (unsigned i = 0; rings && i < rings->count(); ++i) {
                    auto ring = rings->objectAtIndex(i);
                    if (std::find(startingOrbs.begin(), startingOrbs.end(), ring) == startingOrbs.end()) newOrb = true;
                }
                if (newOrb) break;
            }
            if (request.settleAfterTeleport >= 0 && teleportTick >= 0 &&
                tick >= teleportTick + request.settleAfterTeleport)
            {
                break;
            }
            if (request.stopOnLanding) {
                // m_isOnGround alone is not proof of landing: a side collision
                // against a nearby platform can leave a misleading grounded
                // state. Require a real bottom collision on each landing tick.
                // GD resets m_lastCollisionBottom to -1 before every
                // collision pass and writes the contacted object's UID only
                // when the player's bottom actually touches a surface.
                const bool hasBottomContact =
                    simPlayer->m_lastCollisionBottom != -1 ||
                    (simPlayer->m_collisionLogBottom &&
                     simPlayer->m_collisionLogBottom->count() > 0);
                const bool confirmedLanding =
                    simPlayer->m_isOnGround && hasBottomContact;

                if (!confirmedLanding) {
                    if (!simPlayer->m_isOnGround || leftGround) {
                        leftGround = true;
                        ++airTicks;
                    }
                    groundTicks = 0;
                } else if (leftGround && airTicks >= 6) {
                    ++groundTicks;
                    // Require three consecutive actual bottom contacts.
                    if (groundTicks >= 3) {
                        if (!request.fullHorizon) break;
                        // A stable landing is a checkpoint, not the end of the
                        // prediction. Continue so a later hazard in this horizon
                        // can still reject the candidate timing.
                        leftGround = false;
                        airTicks = 0;
                        groundTicks = 0;
                    }
                }
            }
        }
        if (result.outcome == SimOutcome::Survived && request.stopOnLanding &&
            leftGround && groundTicks < 3) {
            // The player genuinely left the ground but never established a
            // stable landing before the horizon. Keep this distinct from
            // m_unknown, which is reserved for unsupported objects/triggers.
            result.outcome = SimOutcome::Fell;
        }

        m_finalX = simPlayer->getPositionX();
        m_finalY = simPlayer->getPositionY();
        // Restore shared pads/rings/triggers after every branch, including
        // death and Unknown exits, before another candidate is simulated.
        restoreObjects();
        m_player = nullptr;
        m_layer = nullptr;
        return result;
    }
}
