// test_rules.cpp - 不需要板子的規則測試
//   g++ -std=c++14 test_rules.cpp -o test_rules && ./test_rules
#include "rules.h"
#include <cstdio>

static int failed = 0;

// 印出一項測試的結果
static void check(bool ok, const char* name) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) failed = 1;
}

// 依序測試天黑判斷、燈號與 AI 驗證規則
int main() {
    const auto HOME = HomeMode::HOME, THEATER = HomeMode::THEATER, AWAY = HomeMode::AWAY;
    const auto LOCKED = VaultState::LOCKED, WAITING = VaultState::WAITING, UNLOCKED = VaultState::UNLOCKED;

    // 板子實測：室內約 350，遮住感測器會超過 410
    check(!isNight(350, 410, true, false), "室內光線是白天");
    check(isNight(800, 410, true, false), "遮住感測器是晚上");
    check(isNight(405, 410, true, true) && !isNight(405, 410, true, false), "門檻附近不會來回切換");
    check(isNight(200, 410, false, false) && !isNight(800, 410, false, false), "相反的接法也能用");

    check(ledMask(HOME, LOCKED, false, false, 0) == 0b0001, "平常只亮綠燈");
    check(ledMask(HOME, LOCKED, true, false, 0) == 0b0011, "天黑自動亮黃燈");
    check(ledMask(THEATER, LOCKED, false, false, 0) == 0b0011, "劇院模式亮黃燈");
    check(ledMask(HOME, WAITING, true, false, 0) == 0b0011 &&
          ledMask(HOME, WAITING, true, false, 4) == 0b0001, "晚上等待授權時黃燈仍會閃");
    check(ledMask(HOME, UNLOCKED, false, false, 0) == 0b0101, "解鎖後亮藍燈");
    check(!(ledMask(HOME, LOCKED, true, false, 0) & 4), "沒解鎖時再暗也不亮藍燈");
    check(ledMask(HOME, LOCKED, false, true, 0) == 0b1001 &&
          ledMask(HOME, LOCKED, false, true, 1) == 0b0001, "警報時紅燈快閃");
    check(ledMask(AWAY, LOCKED, true, false, 0) == 0b1001 &&
          ledMask(AWAY, LOCKED, true, false, 4) == 0b0001, "離家時紅燈慢閃，不開夜間照明");

    AiResult ok;
    ok.camera_ok = ok.yolo_ok = ok.person = ok.badge = true;
    ok.time_ms = 10000;
    check(aiProblem(ok, 10100).empty(), "條件齊全才通過");
    check(!aiProblem(AiResult(), 0).empty(), "還沒有任何畫面：不通過");
    check(!aiProblem(ok, 12000).empty(), "畫面停住：不通過");
    AiResult t = ok; t.camera_ok = false; check(!aiProblem(t, 10100).empty(), "沒有鏡頭：不通過");
    t = ok; t.yolo_ok = false;            check(!aiProblem(t, 10100).empty(), "YOLO 沒載入：不通過");
    t = ok; t.motion = true;              check(!aiProblem(t, 10100).empty(), "有人闖入：不通過");
    t = ok; t.person = false;             check(!aiProblem(t, 10100).empty(), "沒有人：不通過");
    t = ok; t.badge = false;              check(!aiProblem(t, 10100).empty(), "沒有識別證：不通過");

    std::printf(failed ? "\n有測試沒通過\n" : "\n全部通過\n");
    return failed;
}
