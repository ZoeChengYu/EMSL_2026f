#ifndef SENSOR_WORKER_H
#define SENSOR_WORKER_H

#include "hw_interface.h"
#include "system_state.h"

class SensorAndLedWorker {
public:
    SensorAndLedWorker(SharedSystemState& state, HardwareInterface& hw);
    void run();

private:
    SharedSystemState& state_;
    HardwareInterface& hw_;
};

#endif // SENSOR_WORKER_H
