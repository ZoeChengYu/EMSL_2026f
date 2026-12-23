cmake_minimum_required(VERSION 3.5)
project(AlphaSmartHome LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt5 REQUIRED COMPONENTS Widgets)
find_package(OpenCV REQUIRED)
find_package(Threads REQUIRED)

# 中控台
add_executable(alpha_smart_home
    main.cpp mainwindow.cpp house_view.cpp actions.cpp hardware.cpp
    sensor_worker.cpp network_worker.cpp camera_worker.cpp)
target_include_directories(alpha_smart_home PRIVATE ${OpenCV_INCLUDE_DIRS})
target_link_libraries(alpha_smart_home PRIVATE Qt5::Widgets ${OpenCV_LIBS} Threads::Threads)

# YOLO 使用 JetPack 內建的 TensorRT 與 CUDA，程式與 Lab9 相同
find_path(NVINFER_INCLUDE NvInfer.h)
find_library(NVINFER_LIB nvinfer)
find_path(CUDA_INCLUDE cuda_runtime_api.h PATHS /usr/local/cuda/include)
find_library(CUDART_LIB cudart PATHS /usr/local/cuda/lib64)
if(NVINFER_INCLUDE AND NVINFER_LIB AND CUDA_INCLUDE AND CUDART_LIB)
    target_sources(alpha_smart_home PRIVATE yolo_pose.cpp)
    target_compile_definitions(alpha_smart_home PRIVATE
        HAVE_TENSORRT MODEL_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../models")
    target_include_directories(alpha_smart_home PRIVATE ${CUDA_INCLUDE})
    target_link_libraries(alpha_smart_home PRIVATE ${NVINFER_LIB} ${CUDART_LIB})
else()
    message(WARNING "找不到 TensorRT 或 CUDA：YOLO 停用，保險室將無法解鎖")
endif()

# 測試程式
add_executable(test_rules test_rules.cpp)
add_executable(test_driver test_driver.cpp hardware.cpp)
target_link_libraries(test_driver PRIVATE Threads::Threads)
