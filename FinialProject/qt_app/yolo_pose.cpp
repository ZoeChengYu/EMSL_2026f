/*
 * yolo_pose.cpp - TensorRT 8.2.1 / CUDA 10.2 implementation for YOLOv8n-Pose
 */
#include "yolo_pose.hpp"

#include <NvInfer.h>
#include <cuda_runtime_api.h>
#include <opencv2/dnn.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <vector>

namespace {

class TrtLogger : public nvinfer1::ILogger {
public:
    // 只印出警告以上的訊息
    void log(Severity severity, const char *msg) noexcept override {
        if (severity <= Severity::kWARNING) {
            std::fprintf(stderr, "[TensorRT] %s\n", msg);
        }
    }
};

TrtLogger gLogger;

// 檢查 CUDA 呼叫是否成功，失敗就印出原因
bool checkCuda(cudaError_t err, const char *what) {
    if (err == cudaSuccess) return true;
    std::fprintf(stderr, "[CUDA] %s failed: %s\n", what, cudaGetErrorString(err));
    return false;
}

} // namespace

struct YoloPoseTRT::Impl {
    nvinfer1::IRuntime *runtime = nullptr;
    nvinfer1::ICudaEngine *engine = nullptr;
    nvinfer1::IExecutionContext *ctx = nullptr;
    cudaStream_t stream = nullptr;
    void *dev[2] = {nullptr, nullptr};
    int in_idx = 0;
    int out_idx = 1;
    int in_w = 320;
    int in_h = 320;
    int out_c = 56;
    int out_n = 2100;
    double last_infer_ms = 0.0;
    std::vector<float> host_out;

    // 釋放 GPU 記憶體與推論引擎
    void release() {
        if (stream) {
            cudaStreamDestroy(stream);
            stream = nullptr;
        }
        for (int i = 0; i < 2; ++i) {
            if (dev[i]) {
                cudaFree(dev[i]);
                dev[i] = nullptr;
            }
        }
        if (ctx) {
            ctx->destroy();
            ctx = nullptr;
        }
        if (engine) {
            engine->destroy();
            engine = nullptr;
        }
        if (runtime) {
            runtime->destroy();
            runtime = nullptr;
        }
    }

    ~Impl() { release(); }
};

// 建立與釋放推論所需的資源
YoloPoseTRT::YoloPoseTRT() : p_(new Impl()) {}
YoloPoseTRT::~YoloPoseTRT() = default;

// 載入 TensorRT 引擎檔，並準備輸入與輸出的記憶體
bool YoloPoseTRT::load(const std::string &engine_path) {
    p_->release();

    std::ifstream ifs(engine_path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        std::fprintf(stderr, "[YoloPoseTRT] Cannot open engine: %s\n", engine_path.c_str());
        return false;
    }
    std::streamsize sz = ifs.tellg();
    if (sz <= 0) {
        std::fprintf(stderr, "[YoloPoseTRT] Empty engine file: %s\n", engine_path.c_str());
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<char> blob(static_cast<size_t>(sz));
    if (!ifs.read(blob.data(), sz)) {
        std::fprintf(stderr, "[YoloPoseTRT] Failed to read engine file: %s\n", engine_path.c_str());
        return false;
    }

    p_->runtime = nvinfer1::createInferRuntime(gLogger);
    if (!p_->runtime) return false;

    p_->engine = p_->runtime->deserializeCudaEngine(blob.data(), blob.size());
    if (!p_->engine) return false;

    p_->ctx = p_->engine->createExecutionContext();
    if (!p_->ctx) return false;

    p_->in_idx = p_->engine->getBindingIndex("images");
    p_->out_idx = p_->engine->getBindingIndex("output0");
    if (p_->in_idx < 0) p_->in_idx = 0;
    if (p_->out_idx < 0) p_->out_idx = (p_->in_idx == 0) ? 1 : 0;

    nvinfer1::Dims in_dims = p_->engine->getBindingDimensions(p_->in_idx);
    if (in_dims.nbDims == 4 && in_dims.d[2] > 0 && in_dims.d[3] > 0) {
        p_->in_h = in_dims.d[2];
        p_->in_w = in_dims.d[3];
    }

    nvinfer1::Dims out_dims = p_->engine->getBindingDimensions(p_->out_idx);
    if (out_dims.nbDims == 3 && out_dims.d[1] > 0 && out_dims.d[2] > 0) {
        p_->out_c = out_dims.d[1];
        p_->out_n = out_dims.d[2];
    }

    if (p_->out_c < 5 + 3 * NUM_KPT) {
        std::fprintf(stderr, "[YoloPoseTRT] Unexpected output channels: %d\n", p_->out_c);
        return false;
    }

    size_t in_bytes = sizeof(float) * 3 * static_cast<size_t>(p_->in_h) * static_cast<size_t>(p_->in_w);
    size_t out_bytes = sizeof(float) * static_cast<size_t>(p_->out_c) * static_cast<size_t>(p_->out_n);

    if (!checkCuda(cudaMalloc(&p_->dev[p_->in_idx], in_bytes), "cudaMalloc input")) return false;
    if (!checkCuda(cudaMalloc(&p_->dev[p_->out_idx], out_bytes), "cudaMalloc output")) return false;
    if (!checkCuda(cudaStreamCreate(&p_->stream), "cudaStreamCreate")) return false;

    p_->host_out.resize(static_cast<size_t>(p_->out_c) * static_cast<size_t>(p_->out_n));

    std::printf("[YoloPoseTRT] Loaded %s (in=1x3x%dx%d, out=1x%dx%d)\n",
                engine_path.c_str(), p_->in_h, p_->in_w, p_->out_c, p_->out_n);
    return true;
}

// 對一張畫面做推論，找出分數最高的人；沒有人就回傳 false
bool YoloPoseTRT::infer(const cv::Mat &bgr, float conf_thresh, Person &out) {
    if (!p_->ctx || bgr.empty()) return false;

    auto t0 = std::chrono::steady_clock::now();

    const int iw = p_->in_w;
    const int ih = p_->in_h;
    float r = std::min(static_cast<float>(iw) / bgr.cols,
                       static_cast<float>(ih) / bgr.rows);
    int nw = static_cast<int>(std::round(bgr.cols * r));
    int nh = static_cast<int>(std::round(bgr.rows * r));
    int px = (iw - nw) / 2;
    int py = (ih - nh) / 2;

    cv::Mat canvas(ih, iw, CV_8UC3, cv::Scalar(114, 114, 114));
    cv::resize(bgr, canvas(cv::Rect(px, py, nw, nh)), cv::Size(nw, nh));

    cv::Mat blob = cv::dnn::blobFromImage(
        canvas, 1.0 / 255.0, cv::Size(), cv::Scalar(), true, false, CV_32F);

    size_t in_bytes = sizeof(float) * 3 * static_cast<size_t>(iw) * static_cast<size_t>(ih);
    size_t out_bytes = sizeof(float) * p_->host_out.size();

    if (!checkCuda(cudaMemcpyAsync(p_->dev[p_->in_idx], blob.ptr<float>(), in_bytes,
                                   cudaMemcpyHostToDevice, p_->stream), "H2D")) {
        return false;
    }
    if (!p_->ctx->enqueueV2(p_->dev, p_->stream, nullptr)) {
        std::fprintf(stderr, "[YoloPoseTRT] enqueueV2 failed\n");
        return false;
    }
    if (!checkCuda(cudaMemcpyAsync(p_->host_out.data(), p_->dev[p_->out_idx], out_bytes,
                                   cudaMemcpyDeviceToHost, p_->stream), "D2H")) {
        return false;
    }
    if (!checkCuda(cudaStreamSynchronize(p_->stream), "cudaStreamSynchronize")) {
        return false;
    }

    auto t1 = std::chrono::steady_clock::now();
    p_->last_infer_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    const float *o = p_->host_out.data();
    const int N = p_->out_n;

    int best = -1;
    float best_s = conf_thresh;
    for (int i = 0; i < N; ++i) {
        float sc = o[4 * N + i];
        if (sc > best_s) {
            best_s = sc;
            best = i;
        }
    }
    if (best < 0) return false;

    auto unx = [&](float x) { return (x - px) / r; };
    auto uny = [&](float y) { return (y - py) / r; };

    float cx = o[0 * N + best];
    float cy = o[1 * N + best];
    float bw = o[2 * N + best];
    float bh = o[3 * N + best];

    out.box = cv::Rect2f(unx(cx - 0.5f * bw),
                         uny(cy - 0.5f * bh),
                         bw / r,
                         bh / r);
    out.score = best_s;

    for (int k = 0; k < NUM_KPT; ++k) {
        out.kp[k].x = unx(o[(5 + 3 * k + 0) * N + best]);
        out.kp[k].y = uny(o[(5 + 3 * k + 1) * N + best]);
        out.kp[k].conf = o[(5 + 3 * k + 2) * N + best];
    }
    return true;
}

// 上一次推論花費的毫秒數
double YoloPoseTRT::last_ms() const {
    return p_->last_infer_ms;
}
