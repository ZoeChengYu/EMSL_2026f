// test_driver.cpp - 在 TX2 上測試驅動程式與硬體（會響警報、開關門）
#include "hardware.h"
#include "../drivers/smart_home_ioctl.h"

#include <cstdio>
#include <unistd.h>

static int failed = 0;

// 印出一項測試的結果
static void check(bool ok, const char* name) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) failed = 1;
}

// 依序測試密碼、解鎖、門、警報、LED、溫濕度與黑盒子
int main() {
    Hardware hw;
    if (!hw.homeReady()) return 1;

    hw.lock();
    hw.clearLog();
    check(hw.checkPassword("9999") == VAULT_WRONG_PWD, "錯誤密碼被拒絕");
    check(hw.checkPassword("2026") == VAULT_OK, "正確密碼通過");
    check(!hw.setDoor(true), "上鎖時不能直接開門");
    check(hw.unlock("2026", false, true) == VAULT_NO_REMOTE, "沒有授權不能解鎖");
    check(hw.unlock("2026", true, false) == VAULT_NO_AI, "沒有 AI 驗證不能解鎖");
    check(hw.unlock("2026", true, true) == VAULT_OK, "三項都通過才解鎖（門應該打開）");
    sleep(2);
    check(hw.setDoor(false), "關門");
    sleep(2);

    check(hw.setAlarm(true), "警報響 2 秒");
    sleep(2);
    hw.setAlarm(false);

    for (int i = 0; i < 200; i++) hw.setLeds(i % 16);
    check(hw.readLog().find("9999") != std::string::npos, "LED 變化 200 次後，錯誤密碼紀錄還在");

    int humidity = 0, temperature = 0;
    bool dht_ok = false;
    for (int i = 0; i < 5 && !dht_ok; i++) {
        dht_ok = hw.readDht(humidity, temperature);
        if (!dht_ok) sleep(2);
    }
    check(dht_ok, "讀到 DHT11");
    std::printf("濕度 %d%%  溫度 %d C  光敏 %d\n\n%s\n", humidity, temperature, hw.readLight(),
                hw.readLog().c_str());

    hw.lock();
    std::printf(failed ? "有測試沒通過\n" : "全部通過\n");
    return failed;
}
