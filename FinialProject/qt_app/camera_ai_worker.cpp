#include "camera_ai_worker.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <opencv2/dnn.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/objdetect.hpp>
#include <opencv2/videoio.hpp>
#include <thread>
#include <vector>

namespace {

// Data-Parallel worker using cv::parallel_for_ to split frame rows across CPU threads
// for simultaneous Motion Differencing and HSV Specific-Color Badge segmentation.
class ParallelVisionTask : public cv::ParallelLoopBody {
public:
    ParallelVisionTask(const cv::Mat& gray, const cv::Mat& prev_gray, const cv::Mat& hsv,
                       cv::Mat& motion_mask, cv::Mat& color_mask,
                       BadgeColor target_color)
        : gray_(gray), prev_gray_(prev_gray), hsv_(hsv),
          motion_mask_(motion_mask), color_mask_(color_mask),
          target_(target_color) {}

    void operator()(const cv::Range& range) const override {
        for (int r = range.start; r < range.end; ++r) {
            const uchar* g_row = gray_.ptr<uchar>(r);
            const uchar* p_row = prev_gray_.empty() ? nullptr : prev_gray_.ptr<uchar>(r);
            const cv::Vec3b* h_row = hsv_.ptr<cv::Vec3b>(r);
            uchar* m_row = motion_mask_.ptr<uchar>(r);
            uchar* c_row = color_mask_.ptr<uchar>(r);

            for (int c = 0; c < gray_.cols; ++c) {
                // 1. Motion pixel detection
                if (p_row) {
                    int diff = std::abs(static_cast<int>(g_row[c]) - static_cast<int>(p_row[c]));
                    m_row[c] = (diff > 28) ? 255 : 0;
                } else {
                    m_row[c] = 0;
                }

                // 2. Specific color badge segmentation in HSV
                const cv::Vec3b& px = h_row[c];
                uchar H = px[0], S = px[1], V = px[2];
                bool match = false;
                if (S >= 90 && V >= 60) {
                    switch (target_) {
                        case BadgeColor::BLUE:
                            match = (H >= 95 && H <= 130);
                            break;
                        case BadgeColor::GREEN:
                            match = (H >= 40 && H <= 85);
                            break;
                        case BadgeColor::YELLOW:
                            match = (H >= 18 && H <= 38);
                            break;
                        case BadgeColor::RED:
                            match = (H <= 10 || H >= 170);
                            break;
                    }
                }
                c_row[c] = match ? 255 : 0;
            }
        }
    }

private:
    const cv::Mat& gray_;
    const cv::Mat& prev_gray_;
    const cv::Mat& hsv_;
    cv::Mat& motion_mask_;
    cv::Mat& color_mask_;
    BadgeColor target_;
};

cv::Scalar badgeDisplayColor(BadgeColor c) {
    switch (c) {
        case BadgeColor::BLUE:   return cv::Scalar(255, 160, 40);
        case BadgeColor::GREEN:  return cv::Scalar(60, 220, 80);
        case BadgeColor::YELLOW: return cv::Scalar(40, 220, 250);
        case BadgeColor::RED:    return cv::Scalar(60, 60, 240);
    }
    return cv::Scalar(255, 255, 255);
}

const char* badgeColorName(BadgeColor c) {
    switch (c) {
        case BadgeColor::BLUE:   return "BLUE";
        case BadgeColor::GREEN:  return "GREEN";
        case BadgeColor::YELLOW: return "YELLOW";
        case BadgeColor::RED:    return "RED";
    }
    return "BLUE";
}

} // namespace

CameraAiWorker::CameraAiWorker(SharedSystemState& state) : state_(state) {}

void CameraAiWorker::generateSyntheticFrame(cv::Mat& out, int tick, BadgeColor target_color) {
    out = cv::Mat(360, 640, CV_8UC3, cv::Scalar(24, 30, 42));
    // Grid background
    for (int x = 0; x < out.cols; x += 40) {
        cv::line(out, cv::Point(x, 0), cv::Point(x, out.rows), cv::Scalar(35, 44, 60), 1);
    }
    for (int y = 0; y < out.rows; y += 40) {
        cv::line(out, cv::Point(0, y), cv::Point(out.cols, y), cv::Scalar(35, 44, 60), 1);
    }

    // Moving authorized badge simulation
    int cx = 320 + static_cast<int>(120.0 * std::sin(tick * 0.05));
    int cy = 190;
    cv::rectangle(out, cv::Rect(cx - 28, cy - 28, 56, 56), badgeDisplayColor(target_color), cv::FILLED);
    cv::putText(out, "SIMULATED CAM (No /dev/video0)", cv::Point(16, 30),
                cv::FONT_HERSHEY_SIMPLEX, 0.65, cv::Scalar(180, 200, 220), 2);
}

void CameraAiWorker::run() {
    cv::VideoCapture cap;
    bool using_sim = false;
    bool cam_opened = false;

    // Optional YOLOv8 ONNX model via OpenCV DNN
    cv::dnn::Net yolo_net;
    bool has_yolo = false;
    const char* yolo_path = std::getenv("YOLO_ONNX");
    if (!yolo_path || !*yolo_path) yolo_path = "yolov8n.onnx";
    try {
        yolo_net = cv::dnn::readNetFromONNX(yolo_path);
        if (!yolo_net.empty()) {
            has_yolo = true;
        }
    } catch (...) {
        has_yolo = false;
    }

    // Built-in HOG People Detector fallback when no ONNX model is present
    cv::HOGDescriptor hog;
    hog.setSVMDetector(cv::HOGDescriptor::getDefaultPeopleDetector());

    cv::Mat prev_gray;
    int tick = 0;
    auto last_t = std::chrono::steady_clock::now();

    while (state_.running.load()) {
        bool requested = false;
        BadgeColor target_color = BadgeColor::BLUE;
        {
            std::lock_guard<std::mutex> lk(state_.state_mutex);
            requested = state_.camera_requested;
            target_color = state_.target_badge_color;
        }

        if (!requested) {
            if (cam_opened) {
                cap.release();
                cam_opened = false;
                using_sim = false;
                prev_gray.release();
            }
            {
                std::lock_guard<std::mutex> lk(state_.state_mutex);
                state_.camera_active = false;
                state_.ai_motion_detected = false;
                state_.ai_badge_detected = false;
                state_.ai_person_count = 0;
                state_.ai_fps = 0.0;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            continue;
        }

        if (!cam_opened) {
            const char* custom_pipe = std::getenv("SMART_HOME_PIPELINE");
            if (custom_pipe && *custom_pipe) {
                cap.open(custom_pipe, cv::CAP_GSTREAMER);
            } else {
                // Try USB camera via GStreamer, then standard V4L2, then CSI nvarguscamerasrc
                cap.open("v4l2src device=/dev/video0 ! videoconvert ! video/x-raw,format=BGR ! appsink max-buffers=1 drop=true sync=false",
                         cv::CAP_GSTREAMER);
                if (!cap.isOpened()) {
                    cap.open(0);
                }
                if (!cap.isOpened()) {
                    cap.open("nvarguscamerasrc ! video/x-raw(memory:NVMM),width=640,height=480,framerate=30/1 ! nvvidconv ! video/x-raw,format=BGRx ! videoconvert ! video/x-raw,format=BGR ! appsink max-buffers=1 drop=true sync=false",
                             cv::CAP_GSTREAMER);
                }
            }
            using_sim = !cap.isOpened();
            cam_opened = true;
        }

        cv::Mat frame;
        if (!using_sim) {
            if (!cap.read(frame) || frame.empty()) {
                using_sim = true;
                generateSyntheticFrame(frame, tick, target_color);
            }
        } else {
            generateSyntheticFrame(frame, tick, target_color);
        }

        if (frame.cols > 640) {
            cv::resize(frame, frame, cv::Size(640, frame.rows * 640 / frame.cols));
        }

        cv::Mat gray, hsv;
        cv::cvtColor(frame, gray, cv::COLOR_BGR2GRAY);
        cv::GaussianBlur(gray, gray, cv::Size(5, 5), 0);
        cv::cvtColor(frame, hsv, cv::COLOR_BGR2HSV);

        cv::Mat motion_mask(gray.size(), CV_8UC1);
        cv::Mat color_mask(gray.size(), CV_8UC1);

        // Data-parallel execution across CPU cores
        ParallelVisionTask task(gray, prev_gray, hsv, motion_mask, color_mask, target_color);
        cv::parallel_for_(cv::Range(0, gray.rows), task);

        prev_gray = gray.clone();

        // Analyze motion contours
        std::vector<std::vector<cv::Point>> m_contours;
        cv::findContours(motion_mask, m_contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
        double motion_area = 0.0;
        for (const auto& cnt : m_contours) {
            double a = cv::contourArea(cnt);
            if (a > 600.0) {
                motion_area += a;
                cv::Rect r = cv::boundingRect(cnt);
                cv::rectangle(frame, r, cv::Scalar(0, 0, 255), 2);
            }
        }
        bool motion_detected = (motion_area > 3500.0);

        // Analyze specific color badge contours
        std::vector<std::vector<cv::Point>> c_contours;
        cv::findContours(color_mask, c_contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
        bool badge_detected = false;
        for (const auto& cnt : c_contours) {
            double a = cv::contourArea(cnt);
            if (a > 900.0) {
                badge_detected = true;
                cv::Rect r = cv::boundingRect(cnt);
                cv::rectangle(frame, r, cv::Scalar(0, 255, 0), 2);
                cv::putText(frame, std::string("BADGE: ") + badgeColorName(target_color),
                            cv::Point(r.x, std::max(18, r.y - 6)),
                            cv::FONT_HERSHEY_SIMPLEX, 0.55, cv::Scalar(0, 255, 0), 2);
            }
        }

        // AI Person Detection every 5 frames (YOLO ONNX if present, else OpenCV HOG)
        static int cached_persons = 0;
        static std::vector<cv::Rect> cached_boxes;
        if (tick % 5 == 0) {
            cached_boxes.clear();
            if (has_yolo) {
                cv::Mat blob = cv::dnn::blobFromImage(frame, 1.0 / 255.0, cv::Size(320, 320), cv::Scalar(), true, false);
                yolo_net.setInput(blob);
                cv::Mat out = yolo_net.forward();
                // Simplified YOLOv8 [1, 84, N] person (class 0) parser
                if (out.dims == 3 && out.size[1] >= 5) {
                    int rows = out.size[2];
                    cv::Mat det(out.size[1], rows, CV_32F, out.ptr<float>());
                    for (int i = 0; i < rows; ++i) {
                        float conf = det.at<float>(4, i);
                        if (conf > 0.45f) {
                            float cx = det.at<float>(0, i) * frame.cols / 320.0f;
                            float cy = det.at<float>(1, i) * frame.rows / 320.0f;
                            float w = det.at<float>(2, i) * frame.cols / 320.0f;
                            float h = det.at<float>(3, i) * frame.rows / 320.0f;
                            cached_boxes.emplace_back(static_cast<int>(cx - w / 2), static_cast<int>(cy - h / 2),
                                                      static_cast<int>(w), static_cast<int>(h));
                        }
                    }
                }
            } else {
                cv::Mat small_gray;
                cv::resize(gray, small_gray, cv::Size(320, 180));
                std::vector<cv::Rect> found;
                hog.detectMultiScale(small_gray, found, 0.0, cv::Size(8, 8), cv::Size(16, 16), 1.08, 2);
                float sx = static_cast<float>(frame.cols) / 320.0f;
                float sy = static_cast<float>(frame.rows) / 180.0f;
                for (const auto& r : found) {
                    cached_boxes.emplace_back(static_cast<int>(r.x * sx), static_cast<int>(r.y * sy),
                                              static_cast<int>(r.width * sx), static_cast<int>(r.height * sy));
                }
            }
            cached_persons = static_cast<int>(cached_boxes.size());
        }

        for (const auto& b : cached_boxes) {
            cv::rectangle(frame, b, cv::Scalar(255, 200, 0), 2);
            cv::putText(frame, has_yolo ? "YOLO Person" : "AI Person",
                        cv::Point(b.x, std::max(18, b.y - 6)),
                        cv::FONT_HERSHEY_SIMPLEX, 0.5, cv::Scalar(255, 200, 0), 2);
        }

        auto now_t = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now_t - last_t).count();
        last_t = now_t;
        double fps = (dt > 0.001) ? (1.0 / dt) : 30.0;

        char hud[128];
        std::snprintf(hud, sizeof(hud), "AI:%s | Motion:%s | Badge(%s):%s | FPS:%.1f",
                      has_yolo ? "YOLOv8" : "HOG+CV",
                      motion_detected ? "ALERT" : "OK",
                      badgeColorName(target_color),
                      badge_detected ? "PASS" : "NONE",
                      fps);
        cv::rectangle(frame, cv::Rect(0, frame.rows - 28, frame.cols, 28), cv::Scalar(15, 23, 42), cv::FILLED);
        cv::putText(frame, hud, cv::Point(10, frame.rows - 8),
                    cv::FONT_HERSHEY_SIMPLEX, 0.5, cv::Scalar(240, 240, 240), 1);

        {
            std::lock_guard<std::mutex> lk(state_.frame_mutex);
            state_.latest_frame = frame;
        }
        {
            std::lock_guard<std::mutex> lk(state_.state_mutex);
            state_.camera_active = true;
            state_.ai_motion_detected = motion_detected;
            state_.ai_badge_detected = badge_detected;
            state_.ai_person_count = cached_persons;
            state_.ai_fps = fps;
        }

        tick++;
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }

    if (cam_opened) {
        cap.release();
    }
}
