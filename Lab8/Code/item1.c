/*
 * Lab 8 - Item 1  (15%)
 *
 * Data parallelism : worker threads T1, T2 each sum half of 1..50,000,000
 *                    and return the partial sum with pthread_exit().
 * Task parallelism : monitor thread T3 blinks LED 1 every 0.5 s (heartbeat)
 *                    while T1/T2 are busy.
 * Main thread      : pthread_join() T1/T2, add the results, stop T3,
 *                    then keep LED 1 solid ON.
 *
 * LED 1 is driven through the Lab7 driver (/dev/demo, GPIO 254, J21 pin 22).
 *
 * Build: gcc -Wall -O2 -o item1 item1.c -lpthread
 * Run  : sudo ./item1
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <pthread.h>
#include <stdatomic.h>
#include "lab8_led.h"

#define HEARTBEAT_MS 500

typedef struct {
    uint64_t start;
    uint64_t end;
} range_t;

static atomic_int g_stop_monitor = 0;   /* main -> T3: stop blinking */
static int g_led_fd = -1;

/* ---------------- Worker thread (T1 / T2) ---------------- */
static void *worker_thread(void *arg)
{
    const range_t *r = (const range_t *)arg;
    uint64_t sum = 0, i;

    for (i = r->start; i <= r->end; i++)
        sum += i;

    uint64_t *result = malloc(sizeof(*result));
    if (result)
        *result = sum;
    pthread_exit(result);               /* collected by pthread_join() */
}

/* ---------------- Monitor thread (T3) ---------------- */
static void *monitor_thread(void *arg)
{
    int level = 0;
    (void)arg;

    while (!atomic_load(&g_stop_monitor)) {
        level = !level;
        demo_led_set(g_led_fd, 1, level);      /* heartbeat */
        lab8_msleep(HEARTBEAT_MS);
    }
    return NULL;
}

int main(void)
{
    pthread_t t1, t2, t3;
    range_t r1 = { 1, 25000000ULL };
    range_t r2 = { 25000001ULL, 50000000ULL };
    void *ret1 = NULL, *ret2 = NULL;

    g_led_fd = demo_led_open();

    pthread_create(&t3, NULL, monitor_thread, NULL);
    pthread_create(&t1, NULL, worker_thread, &r1);
    pthread_create(&t2, NULL, worker_thread, &r2);

    pthread_join(t1, &ret1);
    pthread_join(t2, &ret2);

    /* Calculation finished: stop the heartbeat, LED 1 stays ON */
    atomic_store(&g_stop_monitor, 1);
    pthread_join(t3, NULL);
    demo_led_set(g_led_fd, 1, 1);

    if (!ret1 || !ret2) {
        fprintf(stderr, "worker thread failed\n");
        free(ret1);
        free(ret2);
        return 1;
    }

    uint64_t s1 = *(uint64_t *)ret1;
    uint64_t s2 = *(uint64_t *)ret2;
    printf("T1    = %llu\n", (unsigned long long)s1);
    printf("T2    = %llu\n", (unsigned long long)s2);
    printf("Total = %llu\n", (unsigned long long)(s1 + s2));

    free(ret1);
    free(ret2);
    if (g_led_fd >= 0)
        close(g_led_fd);
    return 0;
}
