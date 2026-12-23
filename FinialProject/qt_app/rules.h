// rules.h - 判斷規則：不碰硬體、Qt 或 OpenCV，任何電腦都能用 test_rules.cpp 測試
#pragma once

#include <chrono>
#include <string>

enum class HomeMode { HOME, THEATER, AWAY };
enum class VaultState { LOCKED, WAITING, UNLOCKED };

// 鏡頭執行緒對最新一張畫面的判斷結果
struct AiResult {
    bool camera_ok = false; // 有真實的鏡頭畫面
    bool yolo_ok = false;   // YOLO 模型已載入
    bool motion = false;    // 有異常動態
    bool person = false;    // 看到人
    bool badge = false;     // 這個人胸前有合法顏色的識別證
    long long time_ms = 0;  // 這張畫面的時間
};

// 開機後經過的毫秒數，用來計算經過多久
inline long long nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// 判斷是否天黑。dark_high 表示越暗數值越高（我們的板子就是這樣）。
// 天黑後要多亮 10 才算天亮，避免在門檻附近一直切換。
inline bool isNight(int light, int threshold, bool dark_high, bool was_night) {
    int darkness = dark_high ? light - threshold : threshold - light;
    return was_night ? darkness > -10 : darkness >= 0;
}

// 由目前狀態算出 4 顆 LED 的亮滅（bit0~3 = 綠、黃、藍、紅），tick 每 125 毫秒加 1
inline unsigned ledMask(HomeMode mode, VaultState vault, bool night, bool alarm, int tick) {
    bool slow = (tick / 4) % 2 == 0;
    bool fast = tick % 2 == 0;
    bool away = mode == HomeMode::AWAY;

    bool green = true;                                       // 系統正常
    bool yellow = (vault == VaultState::WAITING) ? slow      // 閃爍：等待手機授權
                : mode == HomeMode::THEATER || (night && !away); // 恆亮：情境或夜間照明
    bool blue = vault == VaultState::UNLOCKED;               // 恆亮：已解鎖
    bool red = alarm ? fast : (away && slow);                // 快閃：警報；慢閃：離家警戒中
    return green | yellow << 1 | blue << 2 | red << 3;
}

// AI 不同意開門的原因；回傳空字串表示通過。
// 缺少任何條件，或畫面超過 1.5 秒沒更新，一律不通過。
inline std::string aiProblem(const AiResult& ai, long long now) {
    if (!ai.camera_ok || now - ai.time_ms > 1500) return "沒有即時鏡頭畫面";
    if (!ai.yolo_ok) return "YOLO 模型未載入";
    if (ai.motion) return "偵測到異常動態";
    if (!ai.person) return "還沒看到人";
    if (!ai.badge) return "胸前還沒有合法識別證";
    return "";
}
