#include "sensor_worker.h"

#include <chrono>
#include <thread>

SensorAndLedWorker::SensorAndLedWorker(SharedSystemState& state, HardwareInterface& hw)
    : state_(state), hw_(hw) {}

void SensorAndLedWorker::run() {
    int tick = 0;
    uint32_t last_mask = 0xFFFFFFFF;

    while (state_.running.load()) {
        // Read MCP3008 photoresistor ADC every 250ms (every 2 ticks of 125ms)
        int adc = -1;
        if (tick % 2 == 0) {
            adc = hw_.readAdcSample();
        }

        uint32_t mask = 0;
        {
            std::lock_guard<std::mutex> lk(state_.state_mutex);
            if (adc >= 0) {
                state_.adc_value = adc;
                bool is_night = (adc < state_.dusk_threshold);
                if (is_night && !state_.night_mode) {
                    state_.night_mode = true;
                    if (state_.auto_camera_on_dusk) {
                        state_.camera_requested = true;
                    }
                    state_.status_message = "環境光線變暗 (MCP3008 < 門檻)，啟動夜間調光與 AI 視覺警戒";
                } else if (!is_night && state_.night_mode) {
                    state_.night_mode = false;
                }
            }

            // Compute physical 4-LED bitmask from LedBehavior + night dimming
            for (int i = 0; i < 4; ++i) {
                bool on = false;
                switch (state_.led_behaviors[i]) {
                    case LedBehavior::OFF:
                        on = false;
                        break;
                    case LedBehavior::STEADY:
                        on = true;
                        break;
                    case LedBehavior::BLINK_SLOW:
                        on = ((tick / 4) % 2 == 0); // ~500ms half-period
                        break;
                    case LedBehavior::BLINK_FAST:
                        on = (tick % 2 == 0);       // ~125ms half-period
                        break;
                }

                // Auto ambient lighting: when night_mode is active and LED2/LED3 are OFF,
                // light up LED2 (Yellow) for dusk, and also LED3 (Blue) if very dark (< threshold/2)
                if (!on && state_.night_mode && state_.mode != HomeMode::AWAY) {
                    if (i == 1) on = true;
                    if (i == 2 && state_.adc_value < (state_.dusk_threshold / 2)) on = true;
                }

                state_.led_physical[i] = on;
                if (on) mask |= (1u << i);
            }
        }

        if (mask != last_mask) {
            hw_.setLedMask(mask);
            last_mask = mask;
        }

        tick++;
        std::this_thread::sleep_for(std::chrono::milliseconds(125));
    }
}
