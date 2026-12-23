// hardware.h - 透過 /dev/smart_home 和 /dev/spi_demo 操作硬體
#pragma once

#include <mutex>
#include <string>

class Hardware {
public:
    Hardware();
    ~Hardware();

    bool homeReady() const { return home_fd_ >= 0; }
    bool lightReady() const { return light_fd_ >= 0; }

    int checkPassword(const std::string& password);
    int unlock(const std::string& password, bool remote_ok, bool ai_ok);
    bool lock();
    bool setDoor(bool open);
    bool setAlarm(bool on);
    bool setLeds(unsigned mask);
    bool readDht(int& humidity, int& temperature);
    int readLight();
    std::string readLog();
    void clearLog();

private:
    int home_fd_;
    int light_fd_;
    std::mutex lock_; // 同一時間只讓一個執行緒操作硬體
};
