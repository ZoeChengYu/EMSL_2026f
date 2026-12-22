cmake_minimum_required(VERSION 3.5)
project(AlphaSmartHome VERSION 1.0 LANGUAGES CXX)

set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets)
find_package(OpenCV REQUIRED)
find_package(Threads REQUIRED)

add_executable(alpha_smart_home
    main.cpp
    mainwindow.cpp
    mainwindow.h
    hw_interface.cpp
    hw_interface.h
    network_worker.cpp
    network_worker.h
    sensor_worker.cpp
    sensor_worker.h
    camera_ai_worker.cpp
    camera_ai_worker.h
    system_state.h
)

target_include_directories(alpha_smart_home PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../drivers
    ${OpenCV_INCLUDE_DIRS}
)

target_link_libraries(alpha_smart_home PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    ${OpenCV_LIBS}
    Threads::Threads
)

# Optional headless CLI test tool for kernel driver ioctl + read verification
add_executable(test_cli
    test_cli.cpp
    hw_interface.cpp
    hw_interface.h
)
target_include_directories(test_cli PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../drivers
)
target_link_libraries(test_cli PRIVATE Threads::Threads)
