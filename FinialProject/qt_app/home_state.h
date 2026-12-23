// home_state.h - 所有執行緒共用的狀態
#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <opencv2/core.hpp>
#include "rules.h"

enum class BadgeColor { BLUE, GREEN, YELLOW, RED };

// 一般資料，可以整份複製（畫面更新時會先複製一份再慢慢畫）
struct HomeData {
    // 情境與安全
    HomeMode mode = HomeMode::HOME;
    VaultState vault = VaultState::LOCKED;
    bool door_open = false;
    bool alarm = false;
    long long away_since = 0; // 離家警戒開始的時間
    std::string message = "系統就緒，歡迎回家";

    // 手機授權
    std::string password;     // 已驗證正確、等待手機授權的密碼
    bool ask_phone = false;   // 要請手機授權
    bool phone_ok = false;    // 手機已授權
    bool reset_phone = false; // 要清除手機上的授權
    std::string server = "127.0.0.1";
    bool server_ok = false;

    // 感測器，-1 表示沒有讀到
    int light = -1;
    int light_threshold = 410;
    bool dark_high = true;
    bool night = false;
    int humidity = -1;
    int temperature = -1;
    unsigned leds = 0;

    // 鏡頭與 AI
    bool camera_on = false;
    bool auto_camera = true; // 天黑自動開鏡頭
    BadgeColor badge_color = BadgeColor::BLUE;
    AiResult ai;
    double fps = 0;
    cv::Mat frame;
};

// 加上互斥鎖：讀寫 HomeData 的任何欄位前，都要先鎖住 lock
struct HomeState : HomeData {
    std::mutex lock;
    std::atomic<bool> running{true};
};
