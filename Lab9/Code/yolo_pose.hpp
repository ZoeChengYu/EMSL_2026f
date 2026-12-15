/*
 * yolo_pose.hpp - YOLOv8-Pose TensorRT inference interface (Pimpl)
 */
#ifndef YOLO_POSE_HPP
#define YOLO_POSE_HPP

#include <memory>
#include <string>
#include <opencv2/core.hpp>

enum Kpt {
    NOSE = 0, L_EYE, R_EYE, L_EAR, R_EAR,
    L_SHO = 5, R_SHO, L_ELB, R_ELB,
    L_WRI, R_WRI,
    L_HIP = 11, R_HIP, L_KNE, R_KNE,
    L_ANK, R_ANK, NUM_KPT = 17
};

struct Keypoint {
    float x = 0.0f;
    float y = 0.0f;
    float conf = 0.0f;
};

struct Person {
    cv::Rect2f box;
    float score = 0.0f;
    Keypoint kp[NUM_KPT];
};

class YoloPoseTRT {
public:
    YoloPoseTRT();
    ~YoloPoseTRT();

    YoloPoseTRT(const YoloPoseTRT &) = delete;
    YoloPoseTRT &operator=(const YoloPoseTRT &) = delete;

    bool load(const std::string &engine_path);
    bool infer(const cv::Mat &bgr, float conf_thresh, Person &out);
    double last_ms() const;

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

#endif /* YOLO_POSE_HPP */
