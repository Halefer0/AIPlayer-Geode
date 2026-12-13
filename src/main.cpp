#include <Geode/Geode.hpp>

using namespace geode::prelude;

// First gameplay integration milestone: observe the real player state.
// This hook does not alter physics or send inputs to the game.
class $modify(AIPlayerPlayLayer, PlayLayer) {
    struct Fields {
        float sampleTimer = 0.f;
        bool wasDead = false;
        unsigned int deaths = 0;
    };

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);

        auto player = m_player1;
        if (!player) return;

        const bool dead = player->m_isDead;
        if (dead && !m_fields->wasDead) {
            ++m_fields->deaths;
            log::info("[AIPlayer] Death observed. Total deaths: {}", m_fields->deaths);
        }
        m_fields->wasDead = dead;

        m_fields->sampleTimer += dt;
        if (m_fields->sampleTimer < 0.5f) return;
        m_fields->sampleTimer = 0.f;

        const auto pos = player->getPosition();
        const char* mode = "Cube";
        if (player->m_isShip) mode = "Ship";
        else if (player->m_isBall) mode = "Ball";
        else if (player->m_isBird) mode = "UFO";
        else if (player->m_isDart) mode = "Wave";
        else if (player->m_isRobot) mode = "Robot";
        else if (player->m_isSpider) mode = "Spider";
        else if (player->m_isSwing) mode = "Swing";

        log::info(
            "[AIPlayer][OBS] mode={} x={:.1f} y={:.1f} vy={:.1f} speed={:.2f} "
            "ground={} upsideDown={} dead={} progress={:.1f}% deaths={}",
            mode,
            pos.x,
            pos.y,
            player->getYVelocity(),
            player->m_playerSpeed,
            player->m_isOnGround,
            player->m_isUpsideDown,
            dead,
            getCurrentPercent(),
            m_fields->deaths
        );
    }
};

$on_mod(Loaded) {
    log::info("AI Player v0.2.0 loaded. Gameplay telemetry hook registered.");
}
