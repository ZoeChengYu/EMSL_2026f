// workers.h - 三個背景執行緒（任務平行），各自負責一件事
#pragma once

#include "hardware.h"
#include "home_state.h"

void sensorLoop(HomeState& home, Hardware& hw);  // 感測器、燈號與警報
void networkLoop(HomeState& home, Hardware& hw); // 手機授權與遙控
void cameraLoop(HomeState& home);                // 鏡頭與 AI
