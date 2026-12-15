/* button_event.h - record exchanged between button_dev.ko and user space */
#ifndef BUTTON_EVENT_H
#define BUTTON_EVENT_H

#include <linux/types.h>

struct button_event {
    __u32 seq;      /* button event number of an accepted press, starts at 1   */
    __u32 dropped;  /* cumulative events lost because the kernel queue was full */
    __u64 ts_ns;    /* CLOCK_MONOTONIC time of the interrupt (nanoseconds)      */
};

#endif /* BUTTON_EVENT_H */
