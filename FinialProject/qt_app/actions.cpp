#include "actions.h"
#include "../drivers/smart_home_ioctl.h"

// 切換情境。離家警戒會開鏡頭，10 秒後開始偵測闖入
void setMode(HomeState& home, HomeMode mode) {
    std::lock_guard<std::mutex> guard(home.lock);
    home.mode = mode;
    home.alarm = false;
    if (mode == HomeMode::HOME) {
        home.message = "回家模式，歡迎回家";
    } else if (mode == HomeMode::THEATER) {
        home.message = "劇院模式，情境燈已開啟";
    } else {
        home.camera_on = true;
        home.away_since = nowMs();
        home.message = "離家警戒，10 秒後開始偵測闖入";
    }
}

// 第一重驗證：密碼正確才通知手機，錯誤就直接發出警報
void submitPassword(HomeState& home, Hardware& hw, const std::string& password) {
    int result = hw.checkPassword(password);

    std::lock_guard<std::mutex> guard(home.lock);
    if (home.vault == VaultState::UNLOCKED) {
        home.message = "保險室已經解鎖";
    } else if (result == VAULT_OK) {
        home.vault = VaultState::WAITING;
        home.password = password;
        home.ask_phone = true;
        home.phone_ok = false;
        home.camera_on = true;
        home.alarm = false;
        home.message = "密碼正確，等待手機授權";
    } else if (result == VAULT_WRONG_PWD) {
        home.vault = VaultState::LOCKED;
        home.ask_phone = false;
        home.reset_phone = true;
        home.alarm = true;
        home.message = "密碼錯誤，已寫入黑盒子";
    } else {
        home.message = "驅動程式沒有回應，請先執行 setup_final.sh";
    }
}

// 關門上鎖，並取消進行中的授權
void lockVault(HomeState& home, Hardware& hw) {
    bool ok = hw.lock();

    std::lock_guard<std::mutex> guard(home.lock);
    home.vault = VaultState::LOCKED;
    if (ok) home.door_open = false;
    home.ask_phone = false;
    home.reset_phone = true;
    home.message = ok ? "已上鎖並送出關門指令" : "無法確認門已關上，請檢查伺服馬達和驅動紀錄";
}

// 開門或關門。能不能開由驅動程式決定，沒解鎖就會被拒絕
void setDoor(HomeState& home, Hardware& hw, bool open) {
    bool ok = hw.setDoor(open);

    std::lock_guard<std::mutex> guard(home.lock);
    if (ok) home.door_open = open;
    home.message = ok ? (open ? "已送出開門指令" : "已送出關門指令")
                 : open && home.vault != VaultState::UNLOCKED ? "保險室還沒解鎖，不能開門"
                 : "伺服馬達控制失敗，請檢查驅動紀錄";
}

// 手動開關警報。離家時解除警報，會重新倒數 10 秒再偵測
void setAlarm(HomeState& home, bool on) {
    std::lock_guard<std::mutex> guard(home.lock);
    home.alarm = on;
    home.away_since = nowMs();
    home.message = on ? "警報已啟動" : "警報已解除";
}
