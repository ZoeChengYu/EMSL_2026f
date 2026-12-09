/*
 * Lab 8 - Item 3  (35%)  Button hardware interrupt + GStreamer snapshot
 *
 *   button_dev.ko (kernel)  : GPIO 481 falling-edge IRQ, 30 ms debounce,
 *                             event queue, /dev/button (poll + read)
 *
 *   button_thread   : poll() on /dev/button, read() valid events, push them
 *                     into the shared queue, sem_post() the snapshot thread
 *   camera_thread   : GStreamer pipeline -> appsink -> BGR cv::Mat; keeps only
 *                     the newest complete frame (+ frame number + receive
 *                     time) under a mutex
 *   snapshot_thread : sem_wait() for an event, copy the newest frame under the
 *                     mutex, overlay "Button event / Camera frame", save JPEG
 *                     in snapshots/, LED 3 (GPIO 296, J21 pin 16) lights ~100 ms
 *
 * Camera: default is the USB camera pipeline (v4l2src).  Override with
 *         ITEM3_PIPELINE='...appsink name=frames...'   (CSI example below).
 *
 * Build : make item3           (g++ = C++ front end of gcc, needed for OpenCV)
 * Run   : sudo ./item3         (Ctrl+C to quit)
 */
#include <gst/gst.h>
#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <pthread.h>
#include <semaphore.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "lab8_led.h"
#include "button_driver/button_event.h"

#define LED3_GPIO       296            /* J21 pin 16 */
#define LED3_ON_MS      100
#define QUEUE_CAP       16             /* user-space event queue size */
#define SNAP_DIR        "snapshots"

/* USB camera pipeline (see slides).  CSI camera alternative:
 *  nvarguscamerasrc ! video/x-raw(memory:NVMM),width=1280,height=720,framerate=30/1 !
 *  nvvidconv ! video/x-raw,format=BGRx ! videoconvert ! video/x-raw,format=BGR !
 *  appsink name=frames max-buffers=1 drop=true sync=false
 */
static const char *DEFAULT_PIPELINE =
    "v4l2src device=/dev/video0 ! "
    "videoconvert ! video/x-raw,format=BGR ! "
    "appsink name=frames max-buffers=1 drop=true sync=false";

static std::atomic<int> g_running(1);

/* ---------------- shared newest frame (mutex protected) ---------------- */
static pthread_mutex_t g_frame_lock = PTHREAD_MUTEX_INITIALIZER;
static cv::Mat   g_frame_img;
static uint64_t  g_frame_seq   = 0;
static timespec  g_frame_time  = {0, 0};     /* CLOCK_REALTIME at reception */
static bool      g_frame_valid = false;

/* ---------------- button event queue (mutex) + semaphore ---------------- */
static pthread_mutex_t g_q_lock = PTHREAD_MUTEX_INITIALIZER;
static button_event    g_q[QUEUE_CAP];
static int g_q_head = 0, g_q_tail = 0, g_q_count = 0;
static sem_t g_event_sem;

static int g_led3_fd = -1;                   /* sysfs value fd, -1 = simulated */

static void on_signal(int)
{
    g_running.store(0);
}

static bool queue_push(const button_event &ev)
{
    bool ok = false;
    pthread_mutex_lock(&g_q_lock);
    if (g_q_count < QUEUE_CAP) {
        g_q[g_q_tail] = ev;
        g_q_tail = (g_q_tail + 1) % QUEUE_CAP;
        g_q_count++;
        ok = true;
    }
    pthread_mutex_unlock(&g_q_lock);
    return ok;
}

static bool queue_pop(button_event *ev)
{
    bool ok = false;
    pthread_mutex_lock(&g_q_lock);
    if (g_q_count > 0) {
        *ev = g_q[g_q_head];
        g_q_head = (g_q_head + 1) % QUEUE_CAP;
        g_q_count--;
        ok = true;
    }
    pthread_mutex_unlock(&g_q_lock);
    return ok;
}

static void led3_set(int on)
{
    if (g_led3_fd >= 0) {
        sysfs_gpio_set(g_led3_fd, on);
    } else {
        printf("[LED3] %s\n", on ? "ON" : "OFF");
        fflush(stdout);
    }
}

/* ===================================================================== */
/* button_thread                                                         */
/* ===================================================================== */
static void *button_thread(void *)
{
    const char *dev = lab8_env("BUTTON_DEV", "/dev/button");
    int fd = open(dev, O_RDONLY | O_NONBLOCK);
    uint32_t last_dropped = 0;

    if (fd < 0) {
        fprintf(stderr, "button_thread: cannot open %s: %s "
                        "(insmod button_dev.ko first)\n", dev, strerror(errno));
        g_running.store(0);
        return NULL;
    }

    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;

    while (g_running.load()) {
        int r = poll(&pfd, 1, 200);              /* wait until readable */
        if (r < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            break;
        }
        if (r == 0)
            continue;                            /* timeout: re-check g_running */

        bool got_data = false;
        for (;;) {
            button_event evs[8];
            ssize_t n = read(fd, evs, sizeof(evs));
            if (n < 0) {
                if (errno == EAGAIN)
                    break;
                if (errno == EINTR)
                    continue;
                perror("read /dev/button");
                g_running.store(0);
                break;
            }
            if (n == 0)
                break;
            got_data = true;

            int cnt = (int)(n / (ssize_t)sizeof(button_event));
            for (int i = 0; i < cnt; i++) {
                const button_event &ev = evs[i];

                if (ev.dropped > last_dropped) {
                    printf("Kernel event queue full: %u button event(s) lost\n",
                           ev.dropped - last_dropped);
                    last_dropped = ev.dropped;
                }
                if (queue_push(ev))
                    sem_post(&g_event_sem);      /* wake snapshot_thread */
                else
                    printf("Event %u: event queue full, event dropped\n", ev.seq);
                fflush(stdout);
            }
        }
        if (!got_data)
            lab8_msleep(20);                     /* e.g. POLLHUP: avoid busy loop */
    }

    close(fd);
    return NULL;
}

/* ===================================================================== */
/* camera_thread                                                         */
/* ===================================================================== */
static void *camera_thread(void *)
{
    const char *desc = lab8_env("ITEM3_PIPELINE", DEFAULT_PIPELINE);
    GError *err = NULL;
    GstElement *pipeline = gst_parse_launch(desc, &err);

    if (!pipeline) {
        fprintf(stderr, "camera_thread: cannot build pipeline: %s\n",
                err ? err->message : "unknown error");
        if (err) g_error_free(err);
        return NULL;
    }
    if (err) {
        fprintf(stderr, "camera_thread: pipeline warning: %s\n", err->message);
        g_error_free(err);
    }

    GstElement *element = gst_bin_get_by_name(GST_BIN(pipeline), "frames");
    if (!element) {
        fprintf(stderr, "camera_thread: no appsink named \"frames\" in pipeline\n");
        gst_object_unref(pipeline);
        return NULL;
    }
    GstAppSink *sink = GST_APP_SINK(element);

    if (gst_element_set_state(pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        fprintf(stderr, "camera_thread: cannot start the pipeline (camera busy / missing?)\n");
        gst_object_unref(element);
        gst_object_unref(pipeline);
        return NULL;
    }

    bool ready_printed = false;

    while (g_running.load()) {
        /* wait at most 200 ms so that we notice g_running == 0 */
        GstSample *sample = gst_app_sink_try_pull_sample(sink, 200 * GST_MSECOND);
        if (!sample) {
            if (gst_app_sink_is_eos(sink)) {
                fprintf(stderr, "camera_thread: end of stream\n");
                break;
            }
            continue;
        }

        GstCaps   *caps   = gst_sample_get_caps(sample);
        GstBuffer *buffer = gst_sample_get_buffer(sample);
        GstVideoInfo info;
        GstVideoFrame vframe;

        if (!caps || !buffer || !gst_video_info_from_caps(&info, caps) ||
            GST_VIDEO_INFO_FORMAT(&info) != GST_VIDEO_FORMAT_BGR ||
            !gst_video_frame_map(&vframe, &info, buffer, GST_MAP_READ)) {
            gst_sample_unref(sample);
            continue;
        }

        /* deep copy: the cv::Mat owns its memory after clone() */
        cv::Mat image = cv::Mat(GST_VIDEO_INFO_HEIGHT(&info), GST_VIDEO_INFO_WIDTH(&info),
                                CV_8UC3, GST_VIDEO_FRAME_PLANE_DATA(&vframe, 0),
                                (size_t)GST_VIDEO_FRAME_PLANE_STRIDE(&vframe, 0)).clone();
        gst_video_frame_unmap(&vframe);
        gst_sample_unref(sample);

        timespec now;
        clock_gettime(CLOCK_REALTIME, &now);

        pthread_mutex_lock(&g_frame_lock);       /* keep only the newest frame */
        g_frame_img   = image;
        g_frame_seq  += 1;
        g_frame_time  = now;
        g_frame_valid = true;
        pthread_mutex_unlock(&g_frame_lock);

        if (!ready_printed) {
            printf("Camera ready\n");
            fflush(stdout);
            ready_printed = true;
        }
    }

    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(element);
    gst_object_unref(pipeline);
    return NULL;
}

/* ===================================================================== */
/* snapshot_thread                                                       */
/* ===================================================================== */
static cv::Mat annotate(const cv::Mat &src, uint32_t event_no, uint64_t frame_no)
{
    cv::Mat out;
    char line[64];
    const int bar = 70;                          /* black strip for the text */

    cv::copyMakeBorder(src, out, bar, 0, 0, 0, cv::BORDER_CONSTANT, cv::Scalar(0, 0, 0));

    snprintf(line, sizeof(line), "Button event: %u", event_no);
    cv::putText(out, line, cv::Point(12, 28), cv::FONT_HERSHEY_SIMPLEX, 0.8,
                cv::Scalar(255, 255, 255), 2, cv::LINE_AA);
    snprintf(line, sizeof(line), "Camera frame: %llu", (unsigned long long)frame_no);
    cv::putText(out, line, cv::Point(12, 58), cv::FONT_HERSHEY_SIMPLEX, 0.8,
                cv::Scalar(255, 255, 255), 2, cv::LINE_AA);
    return out;
}

/* encode as JPEG and write the file; returns false and fills err on failure */
static bool save_jpeg(const cv::Mat &img, const char *path, char *err, size_t errlen)
{
    std::vector<uchar> buf;
    std::vector<int> params;
    params.push_back(cv::IMWRITE_JPEG_QUALITY);
    params.push_back(90);

    try {
        if (!cv::imencode(".jpg", img, buf, params) || buf.empty()) {
            snprintf(err, errlen, "JPEG encoding failed");
            return false;
        }
    } catch (const cv::Exception &e) {
        snprintf(err, errlen, "JPEG encoding failed: %s", e.what());
        return false;
    }

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        snprintf(err, errlen, "cannot open file: %s", strerror(errno));
        return false;
    }
    size_t w = fwrite(buf.data(), 1, buf.size(), fp);
    int cl = fclose(fp);
    if (w != buf.size() || cl != 0) {
        snprintf(err, errlen, "write error: %s", strerror(errno));
        return false;
    }
    return true;
}

static void *snapshot_thread(void *)
{
    for (;;) {
        while (sem_wait(&g_event_sem) == -1 && errno == EINTR)
            ;                                    /* wait for a button event */
        if (!g_running.load())
            break;

        button_event ev;
        if (!queue_pop(&ev))
            continue;

        /* copy the newest frame and its info while holding the mutex */
        cv::Mat frame;
        uint64_t frame_no;
        timespec rx;
        bool valid;

        pthread_mutex_lock(&g_frame_lock);
        valid = g_frame_valid;
        if (valid) {
            frame    = g_frame_img.clone();
            frame_no = g_frame_seq;
            rx       = g_frame_time;
        }
        pthread_mutex_unlock(&g_frame_lock);

        if (!valid) {
            printf("Event %u: no valid camera frame yet\n", ev.seq);
            fflush(stdout);
            continue;
        }

        /* shutter feedback: LED 3 on for about 100 ms */
        long long t0 = lab8_mono_ms();
        led3_set(1);

        cv::Mat shot = annotate(frame, ev.seq, frame_no);

        struct tm tmv;
        char stamp[32], path[160], err[160] = "";
        localtime_r(&rx.tv_sec, &tmv);
        strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &tmv);
        snprintf(path, sizeof(path), "%s/%s_%06ld_%06u.jpg", SNAP_DIR, stamp,
                 (long)(rx.tv_nsec / 1000), ev.seq);

        if (save_jpeg(shot, path, err, sizeof(err)))
            printf("Event %u, frame %llu, saved %s\n", ev.seq,
                   (unsigned long long)frame_no, path);
        else
            printf("Event %u, frame %llu, save FAILED (%s): %s\n", ev.seq,
                   (unsigned long long)frame_no, path, err);
        fflush(stdout);

        long long left = LED3_ON_MS - (lab8_mono_ms() - t0);
        if (left > 0)
            lab8_msleep((unsigned)left);
        led3_set(0);
    }
    return NULL;
}

/* ===================================================================== */
/* main                                                                  */
/* ===================================================================== */
int main(int argc, char **argv)
{
    pthread_t t_button, t_camera, t_snapshot;
    int exported = 0;

    gst_init(&argc, &argv);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT,  &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    if (mkdir(SNAP_DIR, 0755) != 0 && errno != EEXIST) {
        fprintf(stderr, "cannot create %s/: %s\n", SNAP_DIR, strerror(errno));
        return 1;
    }

    sem_init(&g_event_sem, 0, 0);

    g_led3_fd = sysfs_gpio_out_open(LED3_GPIO, &exported);
    if (g_led3_fd < 0)
        fprintf(stderr, "[warn] cannot set up GPIO %d for LED 3: LED output will only be printed\n",
                LED3_GPIO);
    else
        led3_set(0);

    pthread_create(&t_button,   NULL, button_thread,   NULL);
    pthread_create(&t_camera,   NULL, camera_thread,   NULL);
    pthread_create(&t_snapshot, NULL, snapshot_thread, NULL);

    printf("Press the button to take a snapshot (Ctrl+C to quit)\n");
    fflush(stdout);

    while (g_running.load())
        lab8_msleep(100);

    /* shutdown: wake snapshot_thread (blocked in sem_wait), then join all */
    sem_post(&g_event_sem);
    pthread_join(t_button,   NULL);
    pthread_join(t_camera,   NULL);
    pthread_join(t_snapshot, NULL);

    /* release resources */
    led3_set(0);
    if (g_led3_fd >= 0)
        close(g_led3_fd);
    if (exported)
        sysfs_gpio_unexport(LED3_GPIO);
    sem_destroy(&g_event_sem);
    printf("Bye\n");
    return 0;
}
