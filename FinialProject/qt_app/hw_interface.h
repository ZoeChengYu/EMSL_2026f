#ifndef HW_INTERFACE_H
#define HW_INTERFACE_H

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

class HardwareInterface {
public:
    HardwareInterface();
    ~HardwareInterface();

    bool isSmartHomeDriverOpen() const { return smart_home_fd_ >= 0; }
    bool isAdcDriverOpen() const { return spi_fd_ >= 0; }

    // LED control via IOCTL_SET_LED_MASK
    bool setLedMask(uint32_t mask);

    // Vault operations via ioctl (triggers kernel Black Box logging)
    int vaultUnlock(const std::string& password, bool remote_authorized, bool ai_verified);
    bool vaultLock();
    bool clearBlackBoxLog();

    // Read Black Box System Log via read() on /dev/smart_home
    std::string readBlackBoxLog();

    // Read MCP3008 photoresistor ADC sample (0..1023) via /dev/spi_demo
    int readAdcSample();

private:
    int smart_home_fd_ = -1;
    int spi_fd_ = -1;
    uint32_t sim_led_mask_ = 0;
    int sim_adc_val_ = 550;
    int sim_adc_dir_ = -15;
    std::vector<std::string> sim_logs_;
    mutable std::mutex hw_mutex_;

    void appendSimLog(const std::string& op, const std::string& pwd, const std::string& res);
};

#endif // HW_INTERFACE_H
