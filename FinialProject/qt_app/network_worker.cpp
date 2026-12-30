#include "workers.h"
#include "actions.h"
#include "../drivers/smart_home_ioctl.h"

#include <netdb.h>
#include <sstream>
#include <sys/socket.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>

// 送出一次 HTTP POST，成功時把回應內容放進 reply
static bool post(const std::string& host, const std::string& path, const std::string& body,
                 std::string& reply) {
    addrinfo hints = {}, *address = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), "8080", &hints, &address) != 0) return false;

    int sock = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
    timeval timeout = {1, 500000};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    bool ok = connect(sock, address->ai_addr, address->ai_addrlen) == 0;
    freeaddrinfo(address);

    std::string request = "POST " + path + " HTTP/1.1\r\nHost: " + host +
                          "\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: " +
                          std::to_string(body.size()) + "\r\n\r\n" + body;
    ok = ok && send(sock, request.data(), request.size(), 0) == (ssize_t)request.size();

    std::string response;
    char part[1024];
    ssize_t n;
    while (ok && (n = recv(sock, part, sizeof(part), 0)) > 0) response.append(part, n);
    close(sock);

    size_t header_end = response.find("\r\n\r\n");
    if (response.compare(0, 12, "HTTP/1.1 200") != 0 || header_end == std::string::npos) return false;
    reply = response.substr(header_end + 4);
    return true;
}

// 每 0.12 秒輪詢手機伺服器：上傳狀態、確認授權結果、執行手機按下的指令
void networkLoop(HomeState& home, Hardware& hw) {
    while (home.running) {
        std::string host, reply;
        std::ostringstream json;
        bool asked, reset;
        {
            std::lock_guard<std::mutex> guard(home.lock);
            const char* modes[] = {"HOME", "THEATER", "AWAY"};
            const char* vaults[] = {"LOCKED", "WAITING", "UNLOCKED"};
            host = home.server;
            asked = home.ask_phone;
            reset = home.reset_phone;
            json << std::boolalpha << "{\"ask\":" << asked << ",\"reset\":" << reset
                 << ",\"status\":{\"mode\":\"" << modes[(int)home.mode]
                 << "\",\"vault\":\"" << vaults[(int)home.vault]
                 << "\",\"doorOpen\":" << home.door_open << ",\"alarm\":" << home.alarm
                 << ",\"night\":" << home.night << ",\"light\":" << home.light
                 << ",\"leds\":" << home.leds << ",\"message\":\"" << home.message << "\"}}";
        }

        bool ok = post(host, "/api/console", json.str(), reply);

        bool try_unlock = false;
        std::string password;
        {
            std::lock_guard<std::mutex> guard(home.lock);
            home.server_ok = ok;
            if (ok && asked) home.ask_phone = false; // 確定送到才清除，斷線時會自動重送
            if (ok && reset) home.reset_phone = false;

            // ask_phone 還在，表示這次回應不是針對最新的請求，先不處理
            if (ok && home.vault == VaultState::WAITING && !home.ask_phone) {
                if (reply.find("\"auth\":\"denied\"") != std::string::npos) {
                    home.vault = VaultState::LOCKED;
                    home.reset_phone = true;
                    home.alarm = true;
                    home.message = "授權被拒絕，已發出警報";
                } else if (reply.find("\"auth\":\"authorized\"") != std::string::npos) {
                    std::string problem = aiProblem(home.ai, nowMs());
                    home.phone_ok = true;
                    try_unlock = problem.empty();
                    password = home.password;
                    if (!try_unlock) home.message = "已授權，AI 驗證中：" + problem;
                }
            }
        }

        // 密碼、授權、AI 三項都通過，才對驅動程式送出解鎖
        if (try_unlock) {
            int result = hw.unlock(password, true, true);
            std::lock_guard<std::mutex> guard(home.lock);
            home.vault = result == VAULT_OK ? VaultState::UNLOCKED : VaultState::LOCKED;
            home.door_open = result == VAULT_OK;
            home.reset_phone = true;
            home.message = result == VAULT_OK ? "三重驗證通過，已送出開門指令"
                         : result == VAULT_SERVO_ERROR ? "伺服馬達未就緒，未解鎖"
                         : "驅動程式拒絕解鎖";
        }

        // 依序執行手機送來的指令，格式為 "commands":["door_open","alarm_off"]
        size_t start = reply.find("\"commands\":[");
        if (ok && start != std::string::npos) {
            std::istringstream list(reply.substr(start + 12));
            std::string command;
            while (std::getline(list, command, '"')) {
                if (command == "mode_home") setMode(home, HomeMode::HOME);
                else if (command == "mode_theater") setMode(home, HomeMode::THEATER);
                else if (command == "mode_away") setMode(home, HomeMode::AWAY);
                else if (command == "door_open") setDoor(home, hw, true);
                else if (command == "door_close") setDoor(home, hw, false);
                else if (command == "lock") lockVault(home, hw);
                else if (command == "alarm_on") setAlarm(home, true);
                else if (command == "alarm_off") setAlarm(home, false);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
    }
}
