#include "workers.h"

#include <thread>

// 每 125 毫秒跑一次：讀感測器、判斷天黑與闖入，再更新燈號和蜂鳴器
void sensorLoop(HomeState& home, Hardware& hw) {
    unsigned last_leds = ~0u;
    bool last_alarm = false;
    int dht_failures = 0;

    for (int tick = 0; home.running; tick++) {
        // 光敏電阻每 0.25 秒、DHT11 每 2 秒讀一次
        int light = (tick % 2 == 0) ? hw.readLight() : -1;
        int humidity = -1, temperature = -1;
        bool read_dht = tick % 16 == 0;
        if (read_dht) dht_failures = hw.readDht(humidity, temperature) ? 0 : dht_failures + 1;

        unsigned leds;
        bool alarm;
        {
            std::lock_guard<std::mutex> guard(home.lock);

            // DHT11 偶爾會讀失敗，連續 5 次才當作沒接上
            if (read_dht && (dht_failures == 0 || dht_failures >= 5)) {
                home.humidity = humidity;
                home.temperature = temperature;
            }

            if (light >= 0) {
                bool was_night = home.night;
                home.light = light;
                home.night = isNight(light, home.light_threshold, home.dark_high, was_night);
                if (home.night && !was_night) {
                    if (home.auto_camera) home.camera_on = true;
                    home.message = "天黑了，已開啟夜間照明與視覺警戒";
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
        if (alarm != last_alarm && hw.setAlarm(alarm)) last_alarm = alarm;
        std::this_thread::sleep_for(std::chrono::milliseconds(125));
    }
}
