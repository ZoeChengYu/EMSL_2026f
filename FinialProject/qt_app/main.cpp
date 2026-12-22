#include <QApplication>
#include <thread>

#include "camera_ai_worker.h"
#include "hw_interface.h"
#include "mainwindow.h"
#include "network_worker.h"
#include "sensor_worker.h"
#include "system_state.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    SharedSystemState state;
    HardwareInterface hw;

    NetworkWorker net_worker(state, hw);
    SensorAndLedWorker sensor_worker(state, hw);
    CameraAiWorker cam_worker(state);

    // Task Parallelism: separate threads for Network Polling, Sensor/LEDs, and Camera+AI
    std::thread t_net(&NetworkWorker::run, &net_worker);
    std::thread t_sensor(&SensorAndLedWorker::run, &sensor_worker);
    std::thread t_cam(&CameraAiWorker::run, &cam_worker);

    MainWindow w(state, hw);
    w.show();

    int ret = app.exec();

    state.running.store(false);
    if (t_net.joinable()) t_net.join();
    if (t_sensor.joinable()) t_sensor.join();
    if (t_cam.joinable()) t_cam.join();

    return ret;
}
