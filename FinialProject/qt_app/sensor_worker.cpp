#include "workers.h"

#include <thread>

// 光線每 50 毫秒取樣，燈號使用獨立的 125 毫秒節拍。
void sensorLoop(HomeState& home, Hardware& hw) {
    unsigned last_leds = ~0u;
    const auto start = nowMs();

    while (home.running) {
        const auto next = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        const int light = hw.readLight();
        const int tick = int((nowMs() - start) / 125);

        unsigned leds;
        bool alarm;
        {
            std::lock_guard<std::mutex> guard(home.lock);

            if (light >= 0) {
                bool was_night = home.night;
                home.light = light;
                home.night = isNight(light, home.light_threshold, home.dark_high, was_night);
                if (home.night && !was_night && home.auto_camera) home.camera_on = true;
                if (home.night != was_night && home.mode == HomeMode::HOME &&
                    !home.alarm && home.vault == VaultState::LOCKED) {
                    home.message = home.night ? "天黑了，已開啟夜間照明" : "天亮了，已關閉夜間照明";
                }
            }

            // 離家 10 秒後看到異常動態，就發出警報
            if (home.mode == HomeMode::AWAY && home.ai.motion && !home.alarm &&
                nowMs() - home.away_since > 10000) {
                home.alarm = true;
                home.message = "偵測到有人闖入";
            }

            alarm = home.alarm;
            leds = ledMask(home.mode, home.vault, home.night, alarm, tick);
            home.leds = leds;
        }

        if (leds != last_leds && hw.setLeds(leds)) last_leds = leds;
        std::this_thread::sleep_until(next);
    }
}
