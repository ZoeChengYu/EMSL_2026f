/*
 * Lab 8 - Item 2  (20%)  Light sensing and compute control
 *
 * Thread A (sensor) : reads the photoresistor ADC value from /dev/spi_demo
 *                     (Lab7 MCP3008 driver) and stores it in a global
 *                     variable protected by a pthread mutex.
 * Thread B (control): waits for the first ADC value, then in a loop
 *                       - locks the mutex, copies the latest ADC value, unlocks
 *                       - bright (ADC <  THRESHOLD): 100 x Counter++ per batch,
 *                         batch interval 20 ms, LED 2 toggles every 0.5 s
 *                       - dark   (ADC >= THRESHOLD): Counter is paused (progress
 *                         kept), LED 2 toggles every 2 s, brightness is still
 *                         re-checked every 20 ms
 *                     When Counter reaches 10000: LED 2 off, Thread A is told
 *                     to stop.
 * Main thread       : pthread_join() both threads, prints "Counter = 10000".
 *
 * LED 2 : Lab7 driver /dev/demo (GPIO 398, J21 pin 29)
 * ADC   : /dev/spi_demo (software SPI MCP3008, channel 0)
 *
 * Build: gcc -Wall -O2 -o item2 item2.c -lpthread
 * Run  : sudo ./item2 [threshold]       (default threshold = 512)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <pthread.h>
#include <stdatomic.h>
#include "lab8_led.h"

#define DEFAULT_THRESHOLD 512
#define COUNTER_TARGET    10000
#define BATCH_SIZE        100
#define BATCH_MS          20
#define LED_BRIGHT_MS     500       /* LED 2 toggle period when bright */
#define LED_DARK_MS       2000      /* LED 2 toggle period when dark   */
#define SAMPLE_MS         100       /* Thread A sampling period        */
#define PRINT_MS          500

/* ---- shared state: latest ADC value, protected by g_adc_lock ---- */
static pthread_mutex_t g_adc_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_adc_cond = PTHREAD_COND_INITIALIZER;
static int g_adc_value  = 0;
static int g_adc_valid  = 0;        /* first sample has arrived        */
static int g_a_failed   = 0;        /* Thread A hit a fatal error      */
static int g_a_done     = 0;        /* Thread A has exited             */

static atomic_int g_stop = 0;       /* B -> A (and Ctrl+C): stop       */
static int g_threshold = DEFAULT_THRESHOLD;
static int g_counter   = 0;         /* written by Thread B only        */
static int g_led_fd    = -1;

static void on_signal(int sig)
{
    (void)sig;
    atomic_store(&g_stop, 1);
}

/* Read one ADC sample (0..1023) from the driver; <0 on error */
static int adc_read(int fd)
{
    char buf[16];
    char *end;
    long v;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);

    if (n <= 0)
        return -1;
    buf[n] = '\0';
    v = strtol(buf, &end, 10);
    if (end == buf || v < 0 || v > 1023)
        return -1;
    return (int)v;
}

/* ---------------- Thread A: sensing ---------------- */
static void *sensor_thread(void *arg)
{
    const char *dev = (const char *)arg;
    int fd = open(dev, O_RDONLY);
    int fails = 0;

    if (fd < 0) {
        fprintf(stderr, "Thread A: cannot open %s: %s\n", dev, strerror(errno));
        pthread_mutex_lock(&g_adc_lock);
        g_a_failed = 1;
        pthread_mutex_unlock(&g_adc_lock);
        goto out;
    }

    while (!atomic_load(&g_stop)) {
        int v = adc_read(fd);

        if (v >= 0) {
            fails = 0;
            pthread_mutex_lock(&g_adc_lock);     /* lock -> update -> unlock */
            g_adc_value = v;
            g_adc_valid = 1;
            pthread_cond_broadcast(&g_adc_cond);
            pthread_mutex_unlock(&g_adc_lock);
        } else if (++fails >= 20) {              /* driver keeps failing */
            fprintf(stderr, "Thread A: ADC read keeps failing\n");
            pthread_mutex_lock(&g_adc_lock);
            g_a_failed = 1;
            pthread_mutex_unlock(&g_adc_lock);
            break;
        }
        lab8_msleep(SAMPLE_MS);
    }
    close(fd);

out:
    pthread_mutex_lock(&g_adc_lock);
    g_a_done = 1;
    pthread_cond_broadcast(&g_adc_cond);         /* wake B if it is waiting */
    pthread_mutex_unlock(&g_adc_lock);
    return NULL;
}

/* ---------------- Thread B: compute + LED control ---------------- */
static void *control_thread(void *arg)
{
    int led_on = 0;
    int last_dark = -1;
    long long last_toggle = 0, last_print = -PRINT_MS;
    (void)arg;

    /* wait for the first ADC sample */
    pthread_mutex_lock(&g_adc_lock);
    while (!g_adc_valid && !g_a_done)
        pthread_cond_wait(&g_adc_cond, &g_adc_lock);
    int ok = g_adc_valid;
    pthread_mutex_unlock(&g_adc_lock);
    if (!ok) {
        atomic_store(&g_stop, 1);
        return NULL;
    }

    while (!atomic_load(&g_stop)) {
        int adc, failed, dark, i;
        long long now;

        /* copy the latest value inside the lock, decide outside of it */
        pthread_mutex_lock(&g_adc_lock);
        adc    = g_adc_value;
        failed = g_a_failed;
        pthread_mutex_unlock(&g_adc_lock);
        if (failed)
            break;

        dark = (adc >= g_threshold);
        now  = lab8_mono_ms();

        /* status line: on state change and every PRINT_MS */
        if (dark != last_dark || now - last_print >= PRINT_MS) {
            printf("ADC=%-4d Threshold=%d  %s  Counter=%d\n", adc, g_threshold,
                   dark ? "DARK   / WAIT" : "BRIGHT / RUN ", g_counter);
            fflush(stdout);
            last_print = now;
            last_dark  = dark;
        }

        if (!dark) {
            /* one batch: 100 x Counter++ (never beyond the target) */
            for (i = 0; i < BATCH_SIZE && g_counter < COUNTER_TARGET; i++)
                g_counter++;
        }
        /* dark: Counter is left untouched -> progress is kept */

        /* LED 2 heartbeat: 0.5 s when bright, 2 s when dark */
        if (now - last_toggle >= (dark ? LED_DARK_MS : LED_BRIGHT_MS)) {
            led_on = !led_on;
            demo_led_set(g_led_fd, 2, led_on);
            last_toggle = now;
        }

        if (g_counter >= COUNTER_TARGET)
            break;

        lab8_msleep(BATCH_MS);          /* batch interval / re-check period */
    }

    demo_led_set(g_led_fd, 2, 0);       /* finished: LED 2 off */
    atomic_store(&g_stop, 1);           /* tell Thread A to stop sampling */
    return NULL;
}

int main(int argc, char **argv)
{
    pthread_t ta, tb;
    const char *adc_dev = lab8_env("ADC_DEV", "/dev/spi_demo");

    if (argc >= 2)
        g_threshold = atoi(argv[1]);

    signal(SIGINT,  on_signal);
    signal(SIGTERM, on_signal);

    g_led_fd = demo_led_open();
    demo_led_set(g_led_fd, 2, 0);

    pthread_create(&ta, NULL, sensor_thread, (void *)adc_dev);
    pthread_create(&tb, NULL, control_thread, NULL);

    pthread_join(ta, NULL);
    pthread_join(tb, NULL);

    printf("Counter = %d\n", g_counter);

    if (g_led_fd >= 0)
        close(g_led_fd);
    return (g_counter == COUNTER_TARGET) ? 0 : 1;
}
