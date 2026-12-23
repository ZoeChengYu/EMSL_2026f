// main.cpp - 阿爾法智慧宅中控台
#include <QApplication>
#include <csignal>
#include <thread>

#include "mainwindow.h"
#include "workers.h"

// 啟動三個背景執行緒與主畫面，關閉視窗後等所有執行緒結束
int main(int argc, char* argv[]) {
    std::signal(SIGPIPE, SIG_IGN); // 伺服器斷線時不要讓程式跟著結束

    QApplication app(argc, argv);
    app.setStyle("Fusion"); // 每台電腦看起來都一樣
    HomeState home;
    Hardware hw;

    std::thread sensor(sensorLoop, std::ref(home), std::ref(hw));
    std::thread network(networkLoop, std::ref(home), std::ref(hw));
    std::thread camera(cameraLoop, std::ref(home));

    MainWindow window(home, hw);
    window.show();
    int result = app.exec();

    home.running = false;
    sensor.join();
    network.join();
    camera.join();
    return result;
}
