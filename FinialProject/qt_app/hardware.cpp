#include "hardware.h"
#include "../drivers/smart_home_ioctl.h"

#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>

// 開啟兩個驅動程式
Hardware::Hardware() {
    home_fd_ = open("/dev/smart_home", O_RDWR);
    light_fd_ = open("/dev/spi_demo", O_RDONLY);
    if (home_fd_ < 0) std::perror("/dev/smart_home");
    if (light_fd_ < 0) std::perror("/dev/spi_demo");
}

// 結束程式時關掉警報和燈，再關閉驅動程式
Hardware::~Hardware() {
    setAlarm(false);
    setLeds(0);
    close(home_fd_);
    close(light_fd_);
}

// 檢查密碼（第一重驗證），會寫進黑盒子但不會解鎖
int Hardware::checkPassword(const std::string& password) {
    std::lock_guard<std::mutex> guard(lock_);
    vault_request req = {};
    std::snprintf(req.password, sizeof(req.password), "%s", password.c_str());
    return ioctl(home_fd_, IOCTL_CHECK_PWD, &req) < 0 ? -99 : req.result;
}

// 三重驗證都帶給驅動程式，由驅動程式決定是否解鎖開門
int Hardware::unlock(const std::string& password, bool remote_ok, bool ai_ok) {
    std::lock_guard<std::mutex> guard(lock_);
    vault_request req = {};
    std::snprintf(req.password, sizeof(req.password), "%s", password.c_str());
    req.remote_authorized = remote_ok;
    req.ai_verified = ai_ok;
    return ioctl(home_fd_, IOCTL_VAULT_UNLOCK, &req) < 0 ? -99 : req.result;
}

// 關門並上鎖
bool Hardware::lock() {
    std::lock_guard<std::mutex> guard(lock_);
    return ioctl(home_fd_, IOCTL_VAULT_LOCK) == 0;
}

// 開門或關門；保險室上鎖時驅動程式會拒絕開門
bool Hardware::setDoor(bool open) {
    std::lock_guard<std::mutex> guard(lock_);
    int32_t value = open;
    return ioctl(home_fd_, IOCTL_SET_DOOR, &value) == 0;
}

// 開始或停止蜂鳴器
bool Hardware::setAlarm(bool on) {
    std::lock_guard<std::mutex> guard(lock_);
    int32_t value = on;
    return ioctl(home_fd_, IOCTL_SET_ALARM, &value) == 0;
}

// 設定 4 顆 LED
bool Hardware::setLeds(unsigned mask) {
    std::lock_guard<std::mutex> guard(lock_);
    uint32_t value = mask;
    return ioctl(home_fd_, IOCTL_SET_LEDS, &value) == 0;
}

// 讀取 DHT11 溫濕度，讀取失敗回傳 false
bool Hardware::readDht(int& humidity, int& temperature) {
    std::lock_guard<std::mutex> guard(lock_);
    dht_reading dht = {};
    if (ioctl(home_fd_, IOCTL_READ_DHT, &dht) < 0) return false;
    humidity = dht.humidity;
    temperature = dht.temperature;
    return true;
}

// 讀取光敏電阻（0~1023），失敗回傳 -1
int Hardware::readLight() {
    std::lock_guard<std::mutex> guard(lock_);
    char text[16] = {};
    if (read(light_fd_, text, sizeof(text) - 1) <= 0) return -1;
    return std::atoi(text);
}

// 讀出整份黑盒子紀錄
std::string Hardware::readLog() {
    std::lock_guard<std::mutex> guard(lock_);
    std::string log;
    char part[1024];
    ssize_t n;
    while ((n = pread(home_fd_, part, sizeof(part), log.size())) > 0) log.append(part, n);
    return log;
}

// 清除黑盒子，清除這個動作本身也會留下紀錄
void Hardware::clearLog() {
    std::lock_guard<std::mutex> guard(lock_);
    ioctl(home_fd_, IOCTL_CLEAR_LOG);
}
