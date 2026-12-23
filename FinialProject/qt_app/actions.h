// actions.h - 使用者的操作，中控台和手機共用同一套
#pragma once

#include "hardware.h"
#include "home_state.h"

void setMode(HomeState& home, HomeMode mode);
void submitPassword(HomeState& home, Hardware& hw, const std::string& password);
void lockVault(HomeState& home, Hardware& hw);
void setDoor(HomeState& home, Hardware& hw, bool open);
void setAlarm(HomeState& home, bool on);
