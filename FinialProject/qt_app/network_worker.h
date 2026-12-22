#ifndef NETWORK_WORKER_H
#define NETWORK_WORKER_H

#include "hw_interface.h"
#include "system_state.h"

class NetworkWorker {
public:
    NetworkWorker(SharedSystemState& state, HardwareInterface& hw);
    void run();

private:
    SharedSystemState& state_;
    HardwareInterface& hw_;

    bool httpRequest(const std::string& host, int port,
                     const std::string& method, const std::string& path,
                     const std::string& body, std::string& response_body);
};

#endif // NETWORK_WORKER_H
