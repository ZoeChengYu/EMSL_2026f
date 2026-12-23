/*
 * yolo_pose.hpp - YOLOv8-Pose TensorRT inference interface (Pimpl)
 */
#ifndef YOLO_POSE_HPP
#define YOLO_POSE_HPP

#include <memory>
#include <string>
#include <opencv2/core.hpp>

#include "points.hpp"
struct Person : Skeleton {
    cv::Rect2f box;
    float score = 0.0f;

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
