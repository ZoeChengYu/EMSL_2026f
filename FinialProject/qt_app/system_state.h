#ifndef SYSTEM_STATE_H
#define SYSTEM_STATE_H

#include <atomic>
#include <mutex>
#include <string>
#include <vector>
#include <opencv2/core.hpp>

enum class HomeMode {
    HOME = 0,
    THEATER,
    AWAY,
    VAULT
};

enum class VaultAuthState {
    LOCKED = 0,
    WAITING_REMOTE,
    UNLOCKED,
    DENIED
};

enum class BadgeColor {
    BLUE = 0,
    GREEN,
    YELLOW,
    RED
};

enum class LedBehavior {
    OFF = 0,
    STEADY,
    BLINK_SLOW,
    BLINK_FAST
};

struct SharedSystemState {
    std::mutex state_mutex;
    std::mutex frame_mutex;

    std::atomic<bool> running{true};

    // Scenario & security state
    HomeMode mode = HomeMode::HOME;
    VaultAuthState vault_state = VaultAuthState::LOCKED;
    bool vault_locked = true;
    bool alarm_active = false;

    // Dual-person remote auth state
    bool auth_request_trigger = false;
    bool auth_reset_trigger = false;
    bool remote_pending = false;
    bool remote_authorized = false;
    bool remote_denied = false;
    std::string pending_password;
    std::string status_message = "系統初始化完成，等待操作";

    // Photoresistor (MCP3008) & auto lighting
    int adc_value = 600;
    int dusk_threshold = 400;
    bool night_mode = false;
    bool auto_camera_on_dusk = true;

    // Camera & AI state
    bool camera_requested = false;
    bool camera_active = false;
    bool ai_motion_detected = false;
    bool ai_badge_detected = false;
    int ai_person_count = 0;
    double ai_fps = 0.0;
    BadgeColor target_badge_color = BadgeColor::BLUE;
    cv::Mat latest_frame; // Protected by frame_mutex

    // LEDs: 0=Green(System), 1=Yellow(WaitAuth), 2=Blue(Unlocked), 3=Red(Alert)
    LedBehavior led_behaviors[4] = {
        LedBehavior::STEADY,
        LedBehavior::OFF,
        LedBehavior::OFF,
        LedBehavior::OFF
    };
    bool led_physical[4] = { true, false, false, false };

    // Server connection
    std::string server_host = "127.0.0.1";
    int server_port = 8080;
    bool server_connected = false;
};

inline const char* homeModeName(HomeMode m) {
    switch (m) {
        case HomeMode::HOME:    return "HOME (回家模式)";
        case HomeMode::THEATER: return "THEATER (劇院模式)";
        case HomeMode::AWAY:    return "AWAY (離家警戒)";
        case HomeMode::VAULT:   return "VAULT (保險室模式)";
    }
    return "UNKNOWN";
}

inline const char* homeModeCode(HomeMode m) {
    switch (m) {
        case HomeMode::HOME:    return "HOME";
        case HomeMode::THEATER: return "THEATER";
        case HomeMode::AWAY:    return "AWAY";
        case HomeMode::VAULT:   return "VAULT";
    }
    return "HOME";
}

#endif // SYSTEM_STATE_H
