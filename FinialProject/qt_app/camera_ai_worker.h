#ifndef CAMERA_AI_WORKER_H
#define CAMERA_AI_WORKER_H

#include "system_state.h"
#include <opencv2/core.hpp>

class CameraAiWorker {
public:
    explicit CameraAiWorker(SharedSystemState& state);
    void run();

private:
    SharedSystemState& state_;

    void generateSyntheticFrame(cv::Mat& out, int tick, BadgeColor target_color);
};

#endif // CAMERA_AI_WORKER_H
