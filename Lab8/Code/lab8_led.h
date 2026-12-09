/*
 * lab8_led.h - small helpers shared by item1 / item2 / item3
 *
 *  - demo_led_*   : LED1..LED4 through the Lab7 character driver (/dev/demo)
 *  - sysfs_gpio_* : plain sysfs GPIO output (used for LED 3 = GPIO 296 in item3)
 *  - lab8_msleep / lab8_mono_ms : timing helpers
 *
 * If /dev/demo cannot be opened (driver not loaded) the LED calls only print
 * a message, so the programs can still be tried on a PC.
 */
#ifndef LAB8_LED_H
#define LAB8_LED_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>

static inline const char *lab8_env(const char *name, const char *def)
{
    const char *v = getenv(name);
    return (v && *v) ? v : def;
}

static inline void lab8_msleep(unsigned int ms)
{
    struct timespec ts;
    ts.tv_sec  = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
        ;
}

static inline long long lab8_mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000L;
}

/* ---------------- Lab7 LED driver (/dev/demo) ---------------- */

static inline int demo_led_open(void)
{
    const char *path = lab8_env("LED_DEV", "/dev/demo");
    int fd = open(path, O_RDWR);
    if (fd < 0)
        fprintf(stderr, "[warn] cannot open %s (%s): LED output will only be printed\n",
                path, strerror(errno));
    return fd;
}

/* led = 1..4, on = 0/1.  fd < 0 -> simulation (print only) */
static inline void demo_led_set(int fd, int led, int on)
{
    char cmd[32];
    int n = snprintf(cmd, sizeof(cmd), "LED%d %s", led, on ? "on" : "off");

    if (fd < 0) {
        printf("[LED%d] %s\n", led, on ? "ON" : "OFF");
        fflush(stdout);
        return;
    }
    if (write(fd, cmd, (size_t)n) != n)
        perror("LED write");
}

/* ---------------- plain sysfs GPIO output ---------------- */

static inline int lab8_write_file(const char *path, const char *text)
{
    int fd = open(path, O_WRONLY);
    ssize_t n;
    if (fd < 0)
        return -1;
    n = write(fd, text, strlen(text));
    close(fd);
    return (n == (ssize_t)strlen(text)) ? 0 : -1;
}

/*
 * Export (if needed) and configure a GPIO as output, initial level low.
 * Returns the fd of the "value" file or -1.  *exported_by_us is set to 1 when
 * this call exported the pin, so the caller can unexport it again at exit.
 */
static inline int sysfs_gpio_out_open(int gpio, int *exported_by_us)
{
    char path[96], num[16];
    int tries;

    *exported_by_us = 0;
    snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d", gpio);
    snprintf(num, sizeof(num), "%d", gpio);

    if (access(path, F_OK) != 0) {
        if (lab8_write_file("/sys/class/gpio/export", num) != 0)
            return -1;
        *exported_by_us = 1;
        for (tries = 0; tries < 20 && access(path, F_OK) != 0; tries++)
            lab8_msleep(50);
    }

    snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/direction", gpio);
    if (lab8_write_file(path, "low") != 0)   /* output, driven low */
        return -1;

    snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/value", gpio);
    return open(path, O_WRONLY);
}

static inline void sysfs_gpio_set(int fd, int on)
{
    if (fd >= 0 && pwrite(fd, on ? "1" : "0", 1, 0) != 1)
        perror("gpio write");
}

static inline void sysfs_gpio_unexport(int gpio)
{
    char num[16];
    snprintf(num, sizeof(num), "%d", gpio);
    lab8_write_file("/sys/class/gpio/unexport", num);
}

#endif /* LAB8_LED_H */
