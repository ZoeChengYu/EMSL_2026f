/*
 * lab9_hw.h - Hardware & timing helpers for Lab 9 (pose_game)
 *
 *  - demo_led_* : control LED1..LED4 via /dev/demo
 *  - adc_read   : read MCP3008 sample (0..1023) via /dev/spi_demo
 *  - mono_ms    : CLOCK_MONOTONIC timestamp in milliseconds
 *  - abs_timeout_ms : build CLOCK_REALTIME timespec for sem_timedwait()
 */
#ifndef LAB9_HW_H
#define LAB9_HW_H

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static inline long long mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static inline struct timespec realtime_after_ms(int ms)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += ms / 1000;
    ts.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }
    return ts;
}

static inline int demo_led_open(void)
{
    const char *path = getenv("LED_DEV");
    if (!path || !*path) path = "/dev/demo";
    int fd = open(path, O_RDWR);
    if (fd < 0) {
        fprintf(stderr, "[warn] cannot open %s (%s): LED output simulated\n",
                path, strerror(errno));
    }
    return fd;
}

/* led = 1..4, on = 0/1 */
static inline void demo_led_set(int fd, int led, int on)
{
    char cmd[32];
    int n = snprintf(cmd, sizeof(cmd), "LED%d %s", led, on ? "on" : "off");
    if (fd < 0) {
        printf("[LED%d] %s\n", led, on ? "ON" : "OFF");
        fflush(stdout);
        return;
    }
    if (write(fd, cmd, (size_t)n) != n) {
        perror("LED write");
    }
}

static inline void demo_leds_apply_mask(int fd, unsigned int mask)
{
    for (int i = 0; i < 4; ++i) {
        demo_led_set(fd, i + 1, (mask >> i) & 1u);
    }
}

/* Read one ADC sample (0..1023) from /dev/spi_demo; returns -1 on error */
static inline int adc_read_sample(int fd)
{
    char buf[16];
    char *end = NULL;
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    if (n <= 0) return -1;
    buf[n] = '\0';
    long v = strtol(buf, &end, 10);
    if (end == buf || v < 0 || v > 1023) return -1;
    return (int)v;
}

#endif /* LAB9_HW_H */
