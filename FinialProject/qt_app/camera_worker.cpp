#include "workers.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>
#include <thread>
#include <vector>

#ifdef HAVE_TENSORRT
#include "yolo_pose.hpp" // 沿用 Lab9 的 YOLOv8n-Pose
#endif

// 開啟鏡頭，並實際讀到一張畫面才算成功。
// 預設先試 CSI 再試 USB，也可用環境變數 CAMERA_PIPELINE 指定。
static bool openCamera(cv::VideoCapture& camera) {
    const std::string sink = " ! videoconvert ! video/x-raw,format=BGR"
                             " ! appsink max-buffers=1 drop=true sync=false";
    std::vector<std::string> pipelines = {
        "nvarguscamerasrc ! video/x-raw(memory:NVMM),width=1280,height=720,framerate=30/1"
        " ! nvvidconv ! video/x-raw,width=640,height=480,format=BGRx" + sink,
        "v4l2src device=/dev/video0 ! video/x-raw,width=640,height=480" + sink};
    if (const char* custom = std::getenv("CAMERA_PIPELINE")) pipelines = {custom};

    for (const std::string& pipeline : pipelines) {
        cv::Mat first;
        if (camera.open(pipeline, cv::CAP_GSTREAMER) && camera.read(first) && !first.empty()) return true;
        camera.release();
    }
    return false;
}

// 開鏡頭、跑 YOLO 找人，再檢查異常動態和識別證顏色
void cameraLoop(HomeState& home) {
    cv::VideoCapture camera;
    cv::Mat last_gray;
    long long next_try = 0, last_time = nowMs();

    bool yolo_ok = false;
#ifdef HAVE_TENSORRT
    YoloPoseTRT yolo;
    yolo_ok = yolo.load(MODEL_DIR "/yolov8n-pose.engine");
#endif
    if (!yolo_ok) std::fprintf(stderr, "YOLO 沒有載入，保險室將無法解鎖\n");

    while (home.running) {
        bool wanted;
        BadgeColor badge_color;
        {
            std::lock_guard<std::mutex> guard(home.lock);
            wanted = home.camera_on;
            badge_color = home.badge_color;
        }

        // 需要時才開鏡頭，開不起來就每 2 秒重試
        if (!wanted) {
            camera.release();
        } else if (!camera.isOpened() && nowMs() >= next_try) {
            if (!openCamera(camera)) next_try = nowMs() + 2000;
            last_gray.release();
        }

        AiResult ai;
        ai.yolo_ok = yolo_ok;
        cv::Mat frame;
        if (!camera.isOpened() || !camera.read(frame) || frame.empty()) {
            camera.release();
            {
                std::lock_guard<std::mutex> guard(home.lock);
                home.ai = ai; // camera_ok 是 false，所以不可能通過驗證
                home.frame = cv::Mat();
                home.fps = 0;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            continue;
        }
        ai.camera_ok = true;
        ai.time_ms = nowMs();

        // 1. YOLO 找人，並用肩膀和臀部的位置算出胸前的範圍
        cv::Rect person_box, chest;
#ifdef HAVE_TENSORRT
        Person person;
        if (yolo_ok && yolo.infer(frame, 0.45f, person)) {
            ai.person = true;
            person_box = person.box;
            const Keypoint &left = person.kp[L_SHO], &right = person.kp[R_SHO];
            const Keypoint &left_hip = person.kp[L_HIP], &right_hip = person.kp[R_HIP];
            if (std::min(left.conf, right.conf) > 0.5f) {
                float x = std::min(left.x, right.x), width = std::abs(left.x - right.x);
                float y = std::min(left.y, right.y), height = width * 1.5f; // 看不到臀部時用肩寬估計
                if (std::min(left_hip.conf, right_hip.conf) > 0.5f) height = std::max(left_hip.y, right_hip.y) - y;
                chest = cv::Rect(x, y, width, height);
            }
        }
#endif

        // 2. 資料平行：把畫面分成多段，由多個 CPU 核心同時計算動態與顏色
        cv::Mat gray, hsv;
        cv::cvtColor(frame, gray, cv::COLOR_BGR2GRAY);
        cv::GaussianBlur(gray, gray, cv::Size(5, 5), 0);
        cv::cvtColor(frame, hsv, cv::COLOR_BGR2HSV);
        if (last_gray.empty()) last_gray = gray;

        cv::Mat motion_mask(gray.size(), CV_8UC1), badge_mask(gray.size(), CV_8UC1);
        cv::parallel_for_(cv::Range(0, gray.rows), [&](const cv::Range& rows) {
            const int hue_min[] = {95, 40, 18, 170}; // 藍、綠、黃、紅
            const int hue_max[] = {130, 85, 38, 180};
            int color = (int)badge_color;
            for (int y = rows.start; y < rows.end; y++) {
                for (int x = 0; x < gray.cols; x++) {
                    int change = std::abs(gray.at<uchar>(y, x) - last_gray.at<uchar>(y, x));
                    motion_mask.at<uchar>(y, x) = change > 28 ? 255 : 0;

                    cv::Vec3b p = hsv.at<cv::Vec3b>(y, x);
                    bool hue_ok = (p[0] >= hue_min[color] && p[0] <= hue_max[color]) ||
                                  (badge_color == BadgeColor::RED && p[0] <= 10);
                    badge_mask.at<uchar>(y, x) = hue_ok && p[1] >= 90 && p[2] >= 60 ? 255 : 0;
                }
            }
        });
        last_gray = gray;

        // 3. 大範圍的變化視為異常動態（紅框）
        std::vector<std::vector<cv::Point>> shapes;
        double motion_area = 0;
        cv::findContours(motion_mask, shapes, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
        for (const auto& shape : shapes) {
            double area = cv::contourArea(shape);
            if (area <= 600) continue;
            motion_area += area;
            cv::rectangle(frame, cv::boundingRect(shape), cv::Scalar(62, 72, 224), 2);
        }
        ai.motion = motion_area > 3500;

        // 4. 識別證要掛在胸前才算數（綠框），旁邊的同色物品不算
        cv::findContours(badge_mask, shapes, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
        for (const auto& shape : shapes) {
            cv::Rect r = cv::boundingRect(shape);
            cv::Point center(r.x + r.width / 2, r.y + r.height / 2);
            if (cv::contourArea(shape) <= 900 || !chest.contains(center)) continue;
            ai.badge = true;
            cv::rectangle(frame, r, cv::Scalar(106, 166, 47), 3);
        }
        if (ai.person) cv::rectangle(frame, person_box, cv::Scalar(35, 166, 246), 2);

        long long now = nowMs();
        {
            std::lock_guard<std::mutex> guard(home.lock);
            home.ai = ai;
            home.frame = frame;
            home.fps = 1000.0 / std::max(1LL, now - last_time);
        }
        last_time = now;
    }
}
