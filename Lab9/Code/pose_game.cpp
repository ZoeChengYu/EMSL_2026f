/*
 * pose_game.cpp - Lab 9: Multi-threaded YOLO-Pose Motion Challenge on Jetson TX2
 *
 * Single process, 5 threads:
 *   1. camera_thread : GStreamer capture -> shared newest frame + frame_sem
 *   2. main thread   : TensorRT GPU YOLO-Pose inference, pose evaluation, UI render
 *   3. timer_thread  : 20 ms tick accumulating 1.5 s pose hold -> sem_post(hw_sem)
 *   4. hw_thread     : 4 LEDs (/dev/demo) + MCP3008 photoresistor (/dev/spi_demo)
 *   5. button_thread : poll(/dev/button) falling-edge ISR events -> reset game + hw_sem
 *
 * All blocking calls have timeouts <= 200 ms. Press 'q' to quit cleanly.
 */
#include <gst/gst.h>
#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#include <opencv2/core.hpp>
#include <opencv2/highgui.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <pthread.h>
#include <semaphore.h>
#include <poll.h>
#include <signal.h>
#include <fcntl.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "lab9_hw.h"
#include "button_driver/button_event.h"
#include "yolo_pose.hpp"
#include "cjk_text.hpp"
#include "pose_judge.hpp"
#include "game.hpp"

namespace {

static const char *DEFAULT_USB_PIPELINE =
    "v4l2src device=/dev/video0 ! "
    "video/x-raw,width=640,height=480,framerate=30/1 ! "
    "videoconvert ! video/x-raw,format=BGR ! "
    "appsink name=frames max-buffers=1 drop=true sync=false";

static const char *DEFAULT_CSI_PIPELINE =
    "nvarguscamerasrc ! "
    "video/x-raw(memory:NVMM),width=1280,height=720,framerate=30/1 ! "
    "nvvidconv ! video/x-raw,width=640,height=480,format=BGRx ! "
    "videoconvert ! video/x-raw,format=BGR ! "
    "appsink name=frames max-buffers=1 drop=true sync=false";


struct AppConfig {
    std::string engine_path = "yolov8n-pose.engine";
    std::string pipeline = DEFAULT_USB_PIPELINE;
    int dark_thresh = 250;
    bool dark_high = false;
    bool headless=false, evidence=false, smooth=false;
    bool auto_start = false;
};

static std::atomic<int> g_running(1);

/* Shared newest camera frame */
static pthread_mutex_t g_frame_mtx = PTHREAD_MUTEX_INITIALIZER;
static cv::Mat g_frame;
static uint64_t g_frame_seq = 0;
static sem_t g_frame_sem;

/* Shared game & hardware state */
static pthread_mutex_t g_state_mtx = PTHREAD_MUTEX_INITIALIZER;
static GameState g_state;
static sem_t g_hw_sem;

static void on_signal(int) {
    g_running.store(0);
}

/* ===================================================================== */
/* Thread 1: camera_thread (GStreamer -> appsink -> shared frame)        */
/* ===================================================================== */
static void *camera_thread(void *arg) {
    const AppConfig *cfg = static_cast<const AppConfig *>(arg);

    GError *err = nullptr;
    GstElement *pipe = gst_parse_launch(cfg->pipeline.c_str(), &err);
    if (!pipe) {
        std::fprintf(stderr, "[camera] gst_parse_launch failed: %s\n",
                     err ? err->message : "unknown");
        if (err) g_error_free(err);
        g_running.store(0);
        return nullptr;
    }

    GstElement *sink_elem = gst_bin_get_by_name(GST_BIN(pipe), "frames");
    if (!sink_elem) {
        std::fprintf(stderr, "[camera] missing appsink named 'frames'\n");
        gst_object_unref(pipe);
        g_running.store(0);
        return nullptr;
    }

    GstAppSink *appsink = GST_APP_SINK(sink_elem);
    gst_element_set_state(pipe, GST_STATE_PLAYING);

    while (g_running.load()) {
        GstSample *sample = gst_app_sink_try_pull_sample(appsink, 100 * GST_MSECOND);
        if (!sample) continue;

        GstCaps *caps = gst_sample_get_caps(sample);
        GstBuffer *buf = gst_sample_get_buffer(sample);
        GstVideoInfo vinfo;
        GstMapInfo map;

        if (caps && buf && gst_video_info_from_caps(&vinfo, caps) &&
            gst_buffer_map(buf, &map, GST_MAP_READ)) {
            int w = GST_VIDEO_INFO_WIDTH(&vinfo);
            int h = GST_VIDEO_INFO_HEIGHT(&vinfo);
            int stride = GST_VIDEO_INFO_PLANE_STRIDE(&vinfo, 0);
            cv::Mat wrapped(h, w, CV_8UC3, map.data, static_cast<size_t>(stride));

            pthread_mutex_lock(&g_frame_mtx);
            wrapped.copyTo(g_frame);
            g_frame_seq++;
            pthread_mutex_unlock(&g_frame_mtx);

            int sem_val = 0;
            if (sem_getvalue(&g_frame_sem, &sem_val) == 0 && sem_val == 0) {
                sem_post(&g_frame_sem);
            }
            gst_buffer_unmap(buf, &map);
        }
        gst_sample_unref(sample);
    }

    gst_element_set_state(pipe, GST_STATE_NULL);
    gst_object_unref(sink_elem);
    gst_object_unref(pipe);
    return nullptr;
}

/* ===================================================================== */
/* Thread 2: button_thread (poll /dev/button -> reset state + hw_sem)    */
/* ===================================================================== */
static void *button_thread(void *) {
    int fd = open("/dev/button", O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        std::fprintf(stderr, "[warn] cannot open /dev/button (%s): button ISR disabled\n",
                     strerror(errno));
    }

    while (g_running.load()) {
        if (fd < 0) {
            lab9_sleep_ms:
            struct timespec ts = {0, 150 * 1000000L};
            nanosleep(&ts, nullptr);
            continue;
        }

        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;

        int ret = poll(&pfd, 1, 150);
        if (ret < 0) {
            if (errno == EINTR) continue;
            perror("[button] poll");
            goto lab9_sleep_ms;
        }
        if (ret == 0) continue;

        if (pfd.revents & POLLIN) {
            struct button_event ev;
            bool pressed = false;
            while (read(fd, &ev, sizeof(ev)) == static_cast<ssize_t>(sizeof(ev))) {
                pressed = true;
            }
            if (pressed) {
                pthread_mutex_lock(&g_state_mtx);
                reset_game_locked(g_state);
                pthread_mutex_unlock(&g_state_mtx);
                sem_post(&g_hw_sem);
                std::printf("[button] Pressed (seq=%u) -> Game started/reset!\n", ev.seq);
            }
        }
    }

    if (fd >= 0) close(fd);
    return nullptr;
}

/* ===================================================================== */
/* Thread 3: timer_thread (20 ms tick accumulating 1.5 s hold)           */
/* ===================================================================== */
static void *timer_thread(void *) {
    const int dt_ms = 20;
    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);

    while (g_running.load()) {
        next.tv_nsec += dt_ms * 1000000L;
        if (next.tv_nsec >= 1000000000L) {
            next.tv_sec += 1;
            next.tv_nsec -= 1000000000L;
        }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);

        bool notify = false;
        long long t = mono_ms();

        pthread_mutex_lock(&g_state_mtx);
        notify = advance_locked(g_state, t);
        pthread_mutex_unlock(&g_state_mtx);

        if (notify) {
            sem_post(&g_hw_sem);
        }
    }
    return nullptr;
}

/* ===================================================================== */
/* Thread 4: hw_thread (4 LEDs + MCP3008 photoresistor ADC)              */
/* ===================================================================== */
static void *hw_thread(void *arg) {
    const AppConfig *cfg = static_cast<const AppConfig *>(arg);
    int led_fd = demo_led_open();
    int adc_fd = open("/dev/spi_demo", O_RDONLY);
    if (adc_fd < 0) {
        std::fprintf(stderr, "[warn] cannot open /dev/spi_demo (%s): ADC simulated\n",
                     strerror(errno));
    }

    unsigned int last_mask = 0xFFFFFFFFu;
    demo_leds_apply_mask(led_fd, 0);
    last_mask = 0;

    while (g_running.load()) {
        struct timespec ts = realtime_after_ms(100);
        sem_timedwait(&g_hw_sem, &ts);
        if (!g_running.load()) break;

        int adc_val = (adc_fd >= 0) ? adc_read_sample(adc_fd) : -1;
        unsigned int cur_mask = 0;

        pthread_mutex_lock(&g_state_mtx);
        if (adc_val >= 0) {
            g_state.adc = adc_val;
            if (cfg->dark_high) {
                g_state.is_dark = (adc_val >= cfg->dark_thresh);
                float t = clamp01(static_cast<float>(cfg->dark_thresh + 100 - adc_val) / 200.0f);
                g_state.conf_thresh = 0.25f + 0.25f * t;
            } else {
                g_state.is_dark = (adc_val <= cfg->dark_thresh);
                float t = clamp01(static_cast<float>(adc_val - (cfg->dark_thresh - 50)) / 100.0f);
                g_state.conf_thresh = 0.25f + 0.25f * t;
            }
            g_state.kp_thresh = g_state.is_dark ? 0.25f : 0.35f;
        }
        cur_mask = g_state.led_mask;
        pthread_mutex_unlock(&g_state_mtx);

        if (cur_mask != last_mask) {
            demo_leds_apply_mask(led_fd, cur_mask);
            last_mask = cur_mask;
        }
    }

    demo_leds_apply_mask(led_fd, 0);
    if (led_fd >= 0) close(led_fd);
    if (adc_fd >= 0) close(adc_fd);
    return nullptr;
}

/* ===================================================================== */
/* Rendering helpers: skeleton + UI overlay                              */
/* ===================================================================== */
static void draw_skeleton(cv::Mat &img, const Person &p, float kt) {
    static const int kPairs[][2] = {
        {L_SHO, L_ELB}, {L_ELB, L_WRI}, {R_SHO, R_ELB}, {R_ELB, R_WRI}, {L_SHO, R_SHO},
        {L_SHO, L_HIP}, {R_SHO, R_HIP}, {L_HIP, R_HIP}, {L_HIP, L_KNE}, {L_KNE, L_ANK},
        {R_HIP, R_KNE}, {R_KNE, R_ANK}, {NOSE, L_EYE}, {NOSE, R_EYE},
        {L_EYE, L_EAR}, {R_EYE, R_EAR}
    };

    cv::rectangle(img, p.box, cv::Scalar(255, 200, 0), 1);

    for (const auto &pr : kPairs) {
        const Keypoint &a = p.kp[pr[0]];
        const Keypoint &b = p.kp[pr[1]];
        if (a.conf < kt || b.conf < kt) continue;
        bool left = (pr[0] % 2 == 1) && pr[0] >= L_SHO;
        cv::line(img,
                 {static_cast<int>(a.x), static_cast<int>(a.y)},
                 {static_cast<int>(b.x), static_cast<int>(b.y)},
                 left ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 165, 255),
                 3, cv::LINE_AA);
    }

    for (int i = 0; i < NUM_KPT; ++i) {
        if (p.kp[i].conf >= kt) {
            cv::circle(img,
                       {static_cast<int>(p.kp[i].x), static_cast<int>(p.kp[i].y)},
                       4, cv::Scalar(0, 0, 255), -1, cv::LINE_AA);
        }
    }
}

static void draw_bar(cv::Mat &img, cv::Rect r, float v, const cv::Scalar &fg) {
    v = clamp01(v);
    cv::Scalar gray(90, 90, 90);
    cv::Scalar white(255, 255, 255);
    cv::rectangle(img, r, gray, -1);
    int fw = static_cast<int>(r.width * v);
    if (fw > 0) {
        cv::rectangle(img, cv::Rect(r.x, r.y, fw, r.height), fg, -1);
    }
    cv::rectangle(img, r, white, 1);
}

static void draw_ui(cv::Mat &img, CjkText &txt, const GameState &s,
                    bool found, double infer_ms, double fps) {
    const cv::Scalar W(255, 255, 255);
    const cv::Scalar G(0, 220, 0);
    const cv::Scalar Y(0, 230, 255);
    const cv::Scalar C(255, 230, 100);
    const cv::Scalar R(80, 80, 255);
    const cv::Scalar GRAY(90, 90, 90);

    int panel_w = std::min(560, img.cols - 20);
    int panel_h = std::min(255, img.rows - 20);
    if (panel_w > 0 && panel_h > 0) {
        cv::Rect area(10, 10, panel_w, panel_h);
        cv::Mat roi = img(area);
        cv::Mat dark(roi.size(), roi.type(), cv::Scalar(0, 0, 0));
        cv::addWeighted(roi, 0.45, dark, 0.55, 0, roi);
    }

    int x0 = 24;
    int y = 20;
    const int dy = 38;

    if (s.phase == PHASE_WAIT) {
        txt.put(img, "請按下實體按鈕開始遊戲", {x0, y}, 26, Y);
    } else if (s.phase == PHASE_CLEARED) {
        txt.put(img, "恭喜通關！按按鈕重新挑戰", {x0, y}, 26, G);
    } else {
        std::string title = std::string("目標：") + level_name(s.level);
        txt.put(img, title, {x0, y}, 26, C);
    }

    y += dy;
    char buf[160];
    int pct = static_cast<int>(clamp01(s.progress) * 100.0f + 0.5f);
    std::snprintf(buf, sizeof(buf), "動作完成度：%d%%", pct);
    txt.put(img, buf, {x0, y}, 22, W);
    draw_bar(img, cv::Rect(260, y + 6, 260, 18), s.progress, s.pose_ok ? G : Y);

    y += dy;
    std::snprintf(buf, sizeof(buf), "姿勢維持：%.1f / 1.5 秒", s.hold_ms / 1000.0);
    txt.put(img, buf, {x0, y}, 22, W);
    draw_bar(img, cv::Rect(260, y + 6, 260, 18), s.hold_ms / 1500.0f, G);

    y += dy;
    std::snprintf(buf, sizeof(buf), "已通過關卡：%d / 4", s.passed);
    txt.put(img, buf, {x0, y}, 22, W);
    for (int i = 0; i < 4; ++i) {
        bool on = ((s.led_mask >> i) & 1u) != 0;
        cv::circle(img, {290 + i * 40, y + 16}, 12, on ? G : GRAY, -1, cv::LINE_AA);
        cv::circle(img, {290 + i * 40, y + 16}, 12, W, 1, cv::LINE_AA);
    }

    y += dy;
    std::snprintf(buf, sizeof(buf), "環境亮度：ADC= %d %s (conf>=%.2f)",
                  s.adc, s.is_dark ? "昏暗" : "明亮", s.conf_thresh);
    txt.put(img, buf, {x0, y}, 21, s.is_dark ? R : W);

    y += dy;
    std::snprintf(buf, sizeof(buf), "%s  推論 %.1f ms  顯示 %.1f FPS",
                  found ? "偵測到人體" : "未偵測到人體", infer_ms, fps);
    txt.put(img, buf, {x0, y}, 20, found ? G : Y);

    if (s.is_dark && img.rows >= 80) {
        cv::rectangle(img, cv::Rect(0, img.rows - 70, img.cols, 70),
                      cv::Scalar(0, 0, 160), -1);
        int tx = std::max(10, img.cols / 2 - 300);
        txt.put(img, "環境光線不足，請補光以利體感追蹤",
                {tx, img.rows - 62}, 36, W);
    }
}

static void parse_args(int argc, char **argv, AppConfig &cfg) {
    if (const char *env_p = std::getenv("POSE_PIPELINE")) {
        if (*env_p) cfg.pipeline = env_p;
    }
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--smooth") cfg.smooth=true;
        else if (a == "--headless") cfg.headless=true;
        else if (a == "--evidence") cfg.evidence=true;
        else if (a == "--csi") {
            cfg.pipeline = DEFAULT_CSI_PIPELINE;
        } else if (a == "--usb") {
            cfg.pipeline = DEFAULT_USB_PIPELINE;
        } else if (a == "--dark-high") {
            cfg.dark_high = true;
        } else if (a == "--auto-start") {
            cfg.auto_start = true;
        } else if (a == "--dark-thresh" && i + 1 < argc) {
            cfg.dark_thresh = std::atoi(argv[++i]);
        } else if (a == "--engine" && i + 1 < argc) {
            cfg.engine_path = argv[++i];
        } else if (a == "--pipeline" && i + 1 < argc) {
            cfg.pipeline = argv[++i];
        } else if (a[0] != '-') {
            cfg.engine_path = a;
        }
    }
}

} // namespace

int main(int argc, char **argv) {
    gst_init(&argc, &argv);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    AppConfig cfg;
    parse_args(argc, argv, cfg);

    if (cfg.auto_start) {
        g_state.phase = PHASE_PLAYING;
    }

    YoloPoseTRT detector;
    if (!detector.load(cfg.engine_path)) {
        std::fprintf(stderr, "Failed to load TensorRT engine: %s\n", cfg.engine_path.c_str());
        return 1;
    }

    CjkText txt;
    if (!txt.init()) { fprintf(stderr,"Missing or corrupt ui.bin\n"); return 1; }

    sem_init(&g_frame_sem, 0, 0);
    sem_init(&g_hw_sem, 0, 0);

    pthread_t th_cam, th_btn, th_tmr, th_hw;
    if (pthread_create(&th_cam, nullptr, camera_thread, &cfg) != 0 ||
        pthread_create(&th_btn, nullptr, button_thread, nullptr) != 0 ||
        pthread_create(&th_tmr, nullptr, timer_thread, nullptr) != 0 ||
        pthread_create(&th_hw, nullptr, hw_thread, &cfg) != 0) {
        std::fprintf(stderr, "pthread_create failed\n");
        g_running.store(0);
        return 1;
    }

    const double kDisplayScale = 2.0;
    uint64_t last_seq = 0;
    auto fps_t0 = std::chrono::steady_clock::now();
    int fps_cnt = 0;
    double fps = 0.0;

    while (g_running.load()) {
        struct timespec ts = realtime_after_ms(100);
        sem_timedwait(&g_frame_sem, &ts);
        if (!g_running.load()) break;

        cv::Mat frame;
        uint64_t seq = 0;
        pthread_mutex_lock(&g_frame_mtx);
        if (!g_frame.empty() && g_frame_seq != last_seq) {
            g_frame.copyTo(frame);
            seq = g_frame_seq;
        }
        pthread_mutex_unlock(&g_frame_mtx);

        if (frame.empty()) {
            int key = cfg.headless ? -1 : cv::waitKey(10) & 0xFF;
            if (key == 'q' || key == 'Q' || key == 27) {
                g_running.store(0);
                break;
            }
            continue;
        }
        last_seq = seq;

        GameState snap;
        pthread_mutex_lock(&g_state_mtx);
        snap = g_state;
        pthread_mutex_unlock(&g_state_mtx);

        Person person;
        bool found = detector.infer(frame, snap.conf_thresh, person);

        // Smooth only trusted observations. Never substitute a missing joint.
        static Skeleton prev{};
        static long long previous_ms=0;
        static uint32_t previous_epoch=0;
        long long sample_ms=mono_ms();
        if(cfg.smooth && found && previous_epoch==snap.epoch && sample_ms-previous_ms<150){
            for(int i=0;i<NUM_KPT;++i){
                Keypoint &a=person.kp[i];
                const Keypoint &b=prev.kp[i];
                if(a.conf>=snap.kp_thresh && b.conf>=snap.kp_thresh &&
                   std::hypot(a.x-b.x,a.y-b.y)<40){
                    a.x=.35f*a.x+.65f*b.x;
                    a.y=.35f*a.y+.65f*b.y;
                }
            }
        }
        previous_ms=found?sample_ms:0;
        previous_epoch=snap.epoch;
        if(found) prev=person;
        if (snap.phase == PHASE_PLAYING) {
            float progress = 0.0f;
            bool ok = found && judge_pose(snap.level, person, snap.kp_thresh, progress);
            if(!ok) progress=std::min(progress,.99f);
            long long now_ms = mono_ms();

            pthread_mutex_lock(&g_state_mtx);
            observe_locked(g_state, snap, ok, progress, now_ms);
            snap = g_state;
            pthread_mutex_unlock(&g_state_mtx);
        } else {
            pthread_mutex_lock(&g_state_mtx);
            snap = g_state;
            pthread_mutex_unlock(&g_state_mtx);
        }

        fps_cnt++;
        auto fps_now = std::chrono::steady_clock::now();
        double elapsed = std::chrono::duration<double>(fps_now - fps_t0).count();
        if (elapsed >= 0.5) {
            fps = fps_cnt / elapsed;
            fps_cnt = 0;
            fps_t0 = fps_now;
        }

        cv::Mat disp;
        cv::resize(frame, disp, cv::Size(), kDisplayScale, kDisplayScale);

        if (found) {
            Person ps = person;
            ps.box = cv::Rect2f(
                static_cast<float>(ps.box.x * kDisplayScale),
                static_cast<float>(ps.box.y * kDisplayScale),
                static_cast<float>(ps.box.width * kDisplayScale),
                static_cast<float>(ps.box.height * kDisplayScale));
            for (auto &k : ps.kp) {
                k.x *= static_cast<float>(kDisplayScale);
                k.y *= static_cast<float>(kDisplayScale);
            }
            draw_skeleton(disp, ps, snap.kp_thresh);
        }

        draw_ui(disp, txt, snap, found, detector.last_ms(), fps);
        if (!cfg.headless) cv::imshow("Pose Challenge", disp);
        static long long preview=0, logtime=0;
        static unsigned captured=0;
        long long now=mono_ms();
        if (cfg.headless && now-preview>=90) {
            preview=now;
            cv::imwrite("next.jpg",disp,{cv::IMWRITE_JPEG_QUALITY,80});
            std::rename("next.jpg","live.jpg");
        }
        if (cfg.evidence) {
            int slot=snap.phase==PHASE_CLEARED ? 5 :
                snap.hold_ms>=1200 ? snap.level+1 : snap.is_dark ? 6 : 0;
            if(slot && !(captured & (1u<<slot))){
                if(cv::imwrite("stage"+std::to_string(slot)+".jpg",disp))
                    captured|=1u<<slot;
            }
        }
        if(now-logtime>=1000){
            logtime=now;
            printf("epoch=%u passed=%d mask=%u hold=%d progress=%.2f ADC=%d dark=%d found=%d infer=%.1f FPS=%.1f\n",
                snap.epoch,snap.passed,snap.led_mask,snap.hold_ms,snap.progress,snap.adc,
                snap.is_dark,found,detector.last_ms(),fps);
            fflush(stdout);
        }

        int key = cfg.headless ? -1 : cv::waitKey(1) & 0xFF;
        if (key == 'q' || key == 'Q' || key == 27) {
            g_running.store(0);
            break;
        } else if (key == 'r' || key == 'R') {
            pthread_mutex_lock(&g_state_mtx);
            reset_game_locked(g_state);
            pthread_mutex_unlock(&g_state_mtx);
            sem_post(&g_hw_sem);
        }
    }

    sem_post(&g_frame_sem);
    sem_post(&g_hw_sem);

    pthread_join(th_cam, nullptr);
    pthread_join(th_btn, nullptr);
    pthread_join(th_tmr, nullptr);
    pthread_join(th_hw, nullptr);

    if(!cfg.headless) cv::destroyAllWindows();
    else std::remove("live.jpg");
    sem_destroy(&g_frame_sem);
    sem_destroy(&g_hw_sem);
    std::printf("[pose_game] Cleanly exited.\n");
    return 0;
}
