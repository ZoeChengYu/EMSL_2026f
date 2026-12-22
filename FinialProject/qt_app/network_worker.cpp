#include "network_worker.h"
#include "../drivers/smart_home_ioctl.h"

#include <arpa/inet.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <netdb.h>
#include <sstream>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

NetworkWorker::NetworkWorker(SharedSystemState& state, HardwareInterface& hw)
    : state_(state), hw_(hw) {}

bool NetworkWorker::httpRequest(const std::string& host, int port,
                                const std::string& method, const std::string& path,
                                const std::string& body, std::string& response_body) {
    struct addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    char port_str[16];
    std::snprintf(port_str, sizeof(port_str), "%d", port);

    if (::getaddrinfo(host.c_str(), port_str, &hints, &res) != 0 || !res) {
        return false;
    }

    int sock = ::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sock < 0) {
        ::freeaddrinfo(res);
        return false;
    }

    struct timeval tv{1, 500000}; // 1.5s timeout
    ::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    if (::connect(sock, res->ai_addr, res->ai_addrlen) < 0) {
        ::close(sock);
        ::freeaddrinfo(res);
        return false;
    }
    ::freeaddrinfo(res);

    std::ostringstream req;
    req << method << " " << path << " HTTP/1.1\r\n"
        << "Host: " << host << ":" << port << "\r\n"
        << "Connection: close\r\n";
    if (!body.empty()) {
        req << "Content-Type: application/json\r\n"
            << "Content-Length: " << body.size() << "\r\n";
    }
    req << "\r\n" << body;

    std::string req_str = req.str();
    size_t sent = 0;
    while (sent < req_str.size()) {
        ssize_t n = ::send(sock, req_str.data() + sent, req_str.size() - sent, 0);
        if (n <= 0) {
            ::close(sock);
            return false;
        }
        sent += static_cast<size_t>(n);
    }

    std::string raw;
    char buf[1024];
    while (true) {
        ssize_t n = ::recv(sock, buf, sizeof(buf), 0);
        if (n <= 0) break;
        raw.append(buf, static_cast<size_t>(n));
    }
    ::close(sock);

    size_t hdr_end = raw.find("\r\n\r\n");
    if (hdr_end == std::string::npos) {
        return false;
    }
    response_body = raw.substr(hdr_end + 4);
    return true;
}

void NetworkWorker::run() {
    while (state_.running.load()) {
        std::string host;
        int port;
        bool do_req = false;
        bool do_reset = false;
        std::string status_json;

        {
            std::lock_guard<std::mutex> lk(state_.state_mutex);
            host = state_.server_host;
            port = state_.server_port;
            do_req = state_.auth_request_trigger;
            do_reset = state_.auth_reset_trigger;
            state_.auth_request_trigger = false;
            state_.auth_reset_trigger = false;

            std::ostringstream js;
            js << "{"
               << "\"mode\":\"" << homeModeCode(state_.mode) << "\","
               << "\"vaultLocked\":" << (state_.vault_locked ? "true" : "false") << ","
               << "\"alarmActive\":" << (state_.alarm_active ? "true" : "false") << ","
               << "\"adcValue\":" << state_.adc_value << ","
               << "\"nightMode\":" << (state_.night_mode ? "true" : "false") << ","
               << "\"aiBadgeDetected\":" << (state_.ai_badge_detected ? "true" : "false") << ","
               << "\"aiMotionDetected\":" << (state_.ai_motion_detected ? "true" : "false") << ","
               << "\"leds\":["
               << (state_.led_physical[0] ? "true" : "false") << ","
               << (state_.led_physical[1] ? "true" : "false") << ","
               << (state_.led_physical[2] ? "true" : "false") << ","
               << (state_.led_physical[3] ? "true" : "false")
               << "]}";
            status_json = js.str();
        }

        std::string resp;
        if (do_reset) {
            httpRequest(host, port, "POST", "/api/auth/reset", "{}", resp);
        }
        if (do_req) {
            httpRequest(host, port, "POST", "/api/auth/request", "{}", resp);
        }

        // Push live telemetry
        bool ok = httpRequest(host, port, "POST", "/api/system/status", status_json, resp);

        // Poll remote authorization status
        std::string auth_resp;
        bool auth_ok = httpRequest(host, port, "GET", "/api/auth/status", "", auth_resp);

        bool should_try_unlock = false;
        std::string pwd_to_try;
        bool remote_auth = false;
        bool ai_ok = false;

        {
            std::lock_guard<std::mutex> lk(state_.state_mutex);
            state_.server_connected = (ok && auth_ok);
            if (auth_ok) {
                bool r_auth = (auth_resp.find("\"authorized\":true") != std::string::npos);
                bool r_pend = (auth_resp.find("\"pending\":true") != std::string::npos);
                bool r_deny = (auth_resp.find("\"denied\":true") != std::string::npos);

                state_.remote_authorized = r_auth;
                state_.remote_pending = r_pend;
                state_.remote_denied = r_deny;

                if (state_.vault_state == VaultAuthState::WAITING_REMOTE) {
                    if (r_deny) {
                        state_.vault_state = VaultAuthState::DENIED;
                        state_.alarm_active = true;
                        state_.led_behaviors[1] = LedBehavior::OFF;
                        state_.led_behaviors[3] = LedBehavior::BLINK_FAST;
                        state_.status_message = "遠端家人已拒絕授權！觸發警戒";
                    } else if (r_auth) {
                        // Remote authorized! Check AI condition if camera is active
                        bool ai_pass = !state_.camera_active ||
                                       (state_.ai_badge_detected && !state_.ai_motion_detected);
                        if (ai_pass) {
                            should_try_unlock = true;
                            pwd_to_try = state_.pending_password;
                            remote_auth = true;
                            ai_ok = true;
                        } else if (state_.ai_motion_detected) {
                            state_.status_message = "遠端已授權，但 AI 偵測到異常動態闖入！暫緩開鎖";
                            state_.led_behaviors[3] = LedBehavior::BLINK_FAST;
                        } else {
                            state_.status_message = "遠端已授權，等待 AI 攝影機確認合法識別證顏色...";
                        }
                    }
                }
            }
        }

        if (should_try_unlock) {
            int res = hw_.vaultUnlock(pwd_to_try, remote_auth, ai_ok);
            std::lock_guard<std::mutex> lk(state_.state_mutex);
            if (res == VAULT_RES_OK) {
                state_.vault_state = VaultAuthState::UNLOCKED;
                state_.vault_locked = false;
                state_.alarm_active = false;
                state_.led_behaviors[0] = LedBehavior::STEADY;
                state_.led_behaviors[1] = LedBehavior::OFF;
                state_.led_behaviors[2] = LedBehavior::STEADY;
                state_.led_behaviors[3] = LedBehavior::OFF;
                state_.status_message = "雙重驗證 + AI 視覺通過！已發送 ioctl 解鎖保險室";
                state_.auth_reset_trigger = true;
            } else if (res == VAULT_RES_WRONG_PWD) {
                state_.vault_state = VaultAuthState::DENIED;
                state_.alarm_active = true;
                state_.led_behaviors[1] = LedBehavior::OFF;
                state_.led_behaviors[3] = LedBehavior::BLINK_FAST;
                state_.status_message = "底層驅動驗證失敗：密碼錯誤 (已寫入黑盒子)";
                state_.auth_reset_trigger = true;
            } else {
                state_.vault_state = VaultAuthState::DENIED;
                state_.led_behaviors[1] = LedBehavior::OFF;
                state_.led_behaviors[3] = LedBehavior::BLINK_SLOW;
                state_.status_message = "底層驅動驗證失敗 (已寫入黑盒子)";
            }
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
}
