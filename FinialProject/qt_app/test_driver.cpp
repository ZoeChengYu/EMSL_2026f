// test_driver.cpp - 在 TX2 上測試驅動程式與硬體（完整測試會開關門）
#include "hardware.h"
#include "../drivers/smart_home_ioctl.h"

#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <string>
#include <unistd.h>

static int failed = 0;

// 印出一項測試的結果
static void check(bool ok, const char* name) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) failed = 1;
}

// 僅操作指定裝置，不建立會在結束時關燈的 Hardware 物件。
static int testServo() {
    int fd = open("/dev/smart_home", O_RDWR);
    if (fd < 0) {
        std::perror("/dev/smart_home");
        return 1;
    }
    int32_t closed = 0;
    std::puts("送出關門訊號，請留意馬達轉臂");
    std::fflush(stdout);
    if (ioctl(fd, IOCTL_SET_DOOR, &closed) < 0) {
        std::perror("DOOR_CLOSE");
        failed = 1;
    } else {
        sleep(2);
        const std::string params = "/sys/module/smart_home_drv/parameters/";
        int pulses = 0, last_us = 0, target = 0;
        std::ifstream(params + "servo_pulses") >> pulses;
        std::ifstream(params + "servo_last_us") >> last_us;
        std::ifstream(params + "door_closed_us") >> target;
        std::printf("關門目標 %d us，已送出 %d 個脈衝，最後高電位 %d us\n",
                    target, pulses, last_us);
        check(pulses >= 25 && target >= 1000 && target <= 2000 &&
              last_us >= target - 100 && last_us <= target + 100,
              "驅動脈衝檢查（實際轉動需現場確認）");
    }
    close(fd);
    return failed;
}

// 無參數才執行完整測試
int main(int argc, char **argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--servo")) return testServo();
    if (argc != 1) {
        std::fprintf(stderr, "用法：%s [--servo]，無參數會開門並清除紀錄\n", argv[0]);
        return 2;
    }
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

    for (int i = 0; i < 200; i++) hw.setLeds(i % 16);
    check(hw.readLog().find("9999") != std::string::npos, "LED 變化 200 次後，錯誤密碼紀錄還在");

    std::printf("光敏 %d\n\n%s\n", hw.readLight(), hw.readLog().c_str());

    hw.lock();
    std::printf(failed ? "有測試沒通過\n" : "全部通過\n");
    return failed;
}
