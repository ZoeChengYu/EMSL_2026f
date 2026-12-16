#pragma once
#include <cstdint>
enum GamePhase {
    PHASE_WAIT = 0,
    PHASE_PLAYING = 1,
    PHASE_CLEARED = 2
};

struct GameState {
    GamePhase phase = PHASE_WAIT;
    int level = 0;           // 0..3
    int passed = 0;          // 0..4
    long long since = 0;
    int hold_ms = 0;         // 0..1500
    unsigned int led_mask = 0;
    uint32_t epoch = 0;

    bool pose_ok = false;
    long long pose_ts_ms = 0;
    float progress = 0.0f;

    int adc = 512;
    bool is_dark = false;
    float conf_thresh = 0.50f;
    float kp_thresh = 0.35f;
};

static void reset_game_locked(GameState &s) {
    s.phase = PHASE_PLAYING;
    s.level = 0;
    s.passed = 0;
    s.hold_ms = 0;
    s.led_mask = 0;
    s.since = 0;
    s.epoch++;
    s.pose_ok = false;
    s.pose_ts_ms = 0;
    s.progress = 0.0f;
}


// A failed frame between timer ticks must also break the streak.
static inline void observe_locked(GameState &s, const GameState &before,
                                  bool ok, float progress, long long now) {
    if (s.phase != PHASE_PLAYING || s.epoch != before.epoch ||
        s.level != before.level) return;
    if (!ok || !s.pose_ok || now - s.pose_ts_ms > 400) {
        s.since = now;
        s.hold_ms = 0;
    }
    s.pose_ok = ok;
    s.pose_ts_ms = now;
    s.progress = ok ? 1.f : progress;
}

// Only confirmed observations count. A stalled camera cannot finish a level.
static inline bool advance_locked(GameState &s, long long now) {
    if (s.phase != PHASE_PLAYING || !s.pose_ok) return false;
    if (now - s.pose_ts_ms > 400) {
        s.pose_ok = false;
        s.progress = 0;
        s.hold_ms = 0;
        return false;
    }
    s.hold_ms = s.pose_ts_ms - s.since;
    if (s.hold_ms < 1500) return false;
    s.led_mask |= 1u << s.level;
    ++s.passed;
    s.pose_ok = false;
    s.hold_ms = 0;
    s.progress = 0;
    if (s.passed == 4) s.phase = PHASE_CLEARED;
    else ++s.level;
    return true;
}
