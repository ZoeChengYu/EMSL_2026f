#include "hw_interface.h"
#include "../drivers/smart_home_ioctl.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

HardwareInterface::HardwareInterface() {
    const char* sh_path = std::getenv("SMART_HOME_DEV");
    if (!sh_path || !*sh_path) sh_path = "/dev/smart_home";
    smart_home_fd_ = ::open(sh_path, O_RDWR);
    if (smart_home_fd_ < 0) {
        std::fprintf(stderr, "[HW] %s not available (%s), running in simulation mode\n",
                     sh_path, std::strerror(errno));
        appendSimLog("DRV_INIT", "-", "SIM_READY");
    }

    const char* spi_path = std::getenv("SPI_DEV");
    if (!spi_path || !*spi_path) spi_path = "/dev/spi_demo";
    spi_fd_ = ::open(spi_path, O_RDONLY);
    if (spi_fd_ < 0) {
        std::fprintf(stderr, "[HW] %s not available (%s), ADC running in simulation mode\n",
                     spi_path, std::strerror(errno));
    }
}

HardwareInterface::~HardwareInterface() {
    if (smart_home_fd_ >= 0) {
        uint32_t zero = 0;
        ::ioctl(smart_home_fd_, IOCTL_SET_LED_MASK, &zero);
        ::close(smart_home_fd_);
    }
    if (spi_fd_ >= 0) {
        ::close(spi_fd_);
    }
}

bool HardwareInterface::setLedMask(uint32_t mask) {
    std::lock_guard<std::mutex> lk(hw_mutex_);
    mask &= 0x0F;
    if (smart_home_fd_ >= 0) {
        if (::ioctl(smart_home_fd_, IOCTL_SET_LED_MASK, &mask) < 0) {
            return false;
        }
        return true;
    }
    sim_led_mask_ = mask;
    return true;
}

int HardwareInterface::vaultUnlock(const std::string& password, bool remote_authorized, bool ai_verified) {
    std::lock_guard<std::mutex> lk(hw_mutex_);
    if (smart_home_fd_ >= 0) {
        struct vault_ioctl_req req;
        std::memset(&req, 0, sizeof(req));
        std::snprintf(req.password, MAX_PWD_LEN, "%s", password.c_str());
        req.remote_authorized = remote_authorized ? 1 : 0;
        req.ai_verified = ai_verified ? 1 : 0;
        req.result = VAULT_RES_WRONG_PWD;
        if (::ioctl(smart_home_fd_, IOCTL_VAULT_UNLOCK, &req) < 0) {
            return -99;
        }
        return req.result;
    }

    // Simulation fallback
    if (password != "2026") {
        appendSimLog("VAULT_UNLOCK", password, "FAIL_WRONG_PWD");
        return VAULT_RES_WRONG_PWD;
    }
    if (!remote_authorized) {
        appendSimLog("VAULT_UNLOCK", password, "FAIL_NO_REMOTE");
        return VAULT_RES_NO_REMOTE_AUTH;
    }
    if (!ai_verified) {
        appendSimLog("VAULT_UNLOCK", password, "FAIL_AI_DENIED");
        return VAULT_RES_AI_DENIED;
    }
    appendSimLog("VAULT_UNLOCK", password, "SUCCESS");
    return VAULT_RES_OK;
}

bool HardwareInterface::vaultLock() {
    std::lock_guard<std::mutex> lk(hw_mutex_);
    if (smart_home_fd_ >= 0) {
        return ::ioctl(smart_home_fd_, IOCTL_VAULT_LOCK) == 0;
    }
    appendSimLog("VAULT_LOCK", "-", "LOCKED");
    return true;
}

bool HardwareInterface::clearBlackBoxLog() {
    std::lock_guard<std::mutex> lk(hw_mutex_);
    if (smart_home_fd_ >= 0) {
        return ::ioctl(smart_home_fd_, IOCTL_CLEAR_LOG) == 0;
    }
    sim_logs_.clear();
    appendSimLog("CLEAR_LOG", "-", "LOG_CLEARED");
    return true;
}

std::string HardwareInterface::readBlackBoxLog() {
    std::lock_guard<std::mutex> lk(hw_mutex_);
    if (smart_home_fd_ >= 0) {
        std::string out;
        char buf[1024];
        ::lseek(smart_home_fd_, 0, SEEK_SET);
        while (true) {
            ssize_t n = ::read(smart_home_fd_, buf, sizeof(buf) - 1);
            if (n <= 0) break;
            buf[n] = '\0';
            out.append(buf, static_cast<size_t>(n));
        }
        return out;
    }

    std::string out;
    for (const auto& line : sim_logs_) {
        out += line;
        out += '\n';
    }
    return out;
}

int HardwareInterface::readAdcSample() {
    std::lock_guard<std::mutex> lk(hw_mutex_);
    if (spi_fd_ >= 0) {
        char buf[32];
        ::lseek(spi_fd_, 0, SEEK_SET);
        ssize_t n = ::read(spi_fd_, buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = '\0';
            char* end = nullptr;
            long val = std::strtol(buf, &end, 10);
            if (end != buf && val >= 0 && val <= 1023) {
                return static_cast<int>(val);
            }
        }
        return -1;
    }

    // Smooth simulation wave between 200 and 850
    sim_adc_val_ += sim_adc_dir_;
    if (sim_adc_val_ <= 220) {
        sim_adc_val_ = 220;
        sim_adc_dir_ = 15;
    } else if (sim_adc_val_ >= 820) {
        sim_adc_val_ = 820;
        sim_adc_dir_ = -15;
    }
    return sim_adc_val_;
}

void HardwareInterface::appendSimLog(const std::string& op, const std::string& pwd, const std::string& res) {
    std::time_t now = std::time(nullptr);
    std::tm tm_val{};
    gmtime_r(&now, &tm_val);
    char line[160];
    std::snprintf(line, sizeof(line),
                  "%04d-%02d-%02d %02d:%02d:%02d.000 UTC | %-12s | PWD:%-10s | %s",
                  tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday,
                  tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec,
                  op.c_str(), pwd.empty() ? "-" : pwd.c_str(), res.c_str());
    if (sim_logs_.size() >= 64) {
        sim_logs_.erase(sim_logs_.begin());
    }
    sim_logs_.emplace_back(line);
}
