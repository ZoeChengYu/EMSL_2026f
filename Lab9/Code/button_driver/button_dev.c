/*
 * button_dev.c - Lab 8 item 3: button hardware-interrupt driver
 *
 *   GPIO 481 (J21 pin 18), falling-edge interrupt, 30 ms debounce.
 *
 *   ISR     : debounce check -> put a valid event into a pre-allocated kfifo
 *             -> wake up the reader.  Nothing else happens in kernel space.
 *   /dev/button (misc device, created automatically)
 *     poll()  : readable when the queue holds events
 *     read()  : returns whole "struct button_event" records
 *               (O_NONBLOCK -> -EAGAIN when empty)
 *
 * Load  : sudo insmod button_dev.ko            (gpio=481 debounce_ms=30)
 * Unload: sudo rmmod button_dev
 *
 * Note: unload the Lab7 button_irq module first - it uses the same GPIO.
 * Target: Jetson TX2 / Linux 4.9 (L4T)
 */
#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/gpio.h>
#include <linux/interrupt.h>
#include <linux/kfifo.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/poll.h>
#include <linux/wait.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>
#include <linux/ktime.h>
#include "button_event.h"

#define DEVICE_NAME "button"
#define QUEUE_SIZE  64              /* number of events, must be a power of 2 */

static int gpio = 481;
module_param(gpio, int, 0444);
MODULE_PARM_DESC(gpio, "GPIO number of the button (default 481 = J21 pin 18)");

static int debounce_ms = 30;
module_param(debounce_ms, int, 0444);
MODULE_PARM_DESC(debounce_ms, "debounce window in ms (default 30)");

/* Event queue is allocated statically at build time -> nothing is allocated in the ISR */
static DEFINE_KFIFO(button_fifo, struct button_event, QUEUE_SIZE);
static DEFINE_SPINLOCK(button_lock);          /* protects fifo + state below */
static DECLARE_WAIT_QUEUE_HEAD(button_wq);

static int  button_irq;
static u32  seq_counter;                      /* accepted presses so far     */
static u32  dropped_total;                    /* lost because queue was full */
static u64  last_ns;
static bool have_last;

/* ------------------------------------------------------------------ */
/* ISR                                                                */
/* ------------------------------------------------------------------ */
static irqreturn_t button_isr(int irq, void *dev_id)
{
    u64 now = ktime_get_ns();
    struct button_event ev;
    unsigned long flags;
    bool queued = false;

    spin_lock_irqsave(&button_lock, flags);

    /* debounce: ignore edges closer than debounce_ms to the last accepted one */
    if (have_last && (now - last_ns) < (u64)debounce_ms * NSEC_PER_MSEC) {
        spin_unlock_irqrestore(&button_lock, flags);
        return IRQ_HANDLED;
    }
    last_ns   = now;
    have_last = true;

    if (kfifo_is_full(&button_fifo)) {
        dropped_total++;                      /* user space is told via .dropped */
    } else {
        ev.seq     = ++seq_counter;
        ev.dropped = dropped_total;
        ev.ts_ns   = now;
        kfifo_in(&button_fifo, &ev, 1);
        queued = true;
    }

    spin_unlock_irqrestore(&button_lock, flags);

    if (queued)
        wake_up_interruptible(&button_wq);    /* wake the waiting reader */
    return IRQ_HANDLED;
}

/* ------------------------------------------------------------------ */
/* file operations                                                    */
/* ------------------------------------------------------------------ */
static ssize_t button_read(struct file *file, char __user *buf,
                           size_t count, loff_t *ppos)
{
    struct button_event ev;
    size_t done = 0;
    unsigned long flags;
    unsigned int got;
    int ret;

    if (count < sizeof(ev))
        return -EINVAL;

    while (done + sizeof(ev) <= count) {
        spin_lock_irqsave(&button_lock, flags);
        got = kfifo_out(&button_fifo, &ev, 1);
        spin_unlock_irqrestore(&button_lock, flags);

        if (!got) {
            if (done)
                break;                        /* return what we already have */
            if (file->f_flags & O_NONBLOCK)
                return -EAGAIN;
            ret = wait_event_interruptible(button_wq,
                                           !kfifo_is_empty(&button_fifo));
            if (ret)
                return ret;                   /* -ERESTARTSYS on signal */
            continue;
        }

        if (copy_to_user(buf + done, &ev, sizeof(ev)))
            return done ? (ssize_t)done : -EFAULT;
        done += sizeof(ev);
    }
    return done;
}

static unsigned int button_poll(struct file *file, poll_table *wait)
{
    unsigned int mask = 0;

    poll_wait(file, &button_wq, wait);
    if (!kfifo_is_empty(&button_fifo))
        mask |= POLLIN | POLLRDNORM;
    return mask;
}

static const struct file_operations button_fops = {
    .owner  = THIS_MODULE,
    .read   = button_read,
    .poll   = button_poll,
    .llseek = no_llseek,
};

static struct miscdevice button_misc = {
    .minor = MISC_DYNAMIC_MINOR,
    .name  = DEVICE_NAME,                     /* -> /dev/button */
    .fops  = &button_fops,
};

/* ------------------------------------------------------------------ */
/* init / exit                                                        */
/* ------------------------------------------------------------------ */
static int __init button_dev_init(void)
{
    int ret;

    ret = gpio_request(gpio, "lab8_button");
    if (ret) {
        pr_err("button_dev: gpio_request(%d) failed: %d "
               "(is button_irq.ko still loaded?)\n", gpio, ret);
        return ret;
    }

    ret = gpio_direction_input(gpio);
    if (ret)
        goto err_gpio;

    ret = gpio_to_irq(gpio);
    if (ret < 0)
        goto err_gpio;
    button_irq = ret;

    ret = misc_register(&button_misc);
    if (ret) {
        pr_err("button_dev: misc_register failed: %d\n", ret);
        goto err_gpio;
    }

    ret = request_irq(button_irq, button_isr, IRQF_TRIGGER_FALLING,
                      "lab8_button", NULL);
    if (ret) {
        pr_err("button_dev: request_irq(%d) failed: %d\n", button_irq, ret);
        goto err_misc;
    }

    pr_info("button_dev: loaded (gpio=%d irq=%d falling edge, debounce=%dms, "
            "queue=%d events), device /dev/%s\n",
            gpio, button_irq, debounce_ms, QUEUE_SIZE, DEVICE_NAME);
    return 0;

err_misc:
    misc_deregister(&button_misc);
err_gpio:
    gpio_free(gpio);
    return ret;
}

static void __exit button_dev_exit(void)
{
    free_irq(button_irq, NULL);
    misc_deregister(&button_misc);
    gpio_free(gpio);
    pr_info("button_dev: unloaded (accepted=%u dropped=%u)\n",
            seq_counter, dropped_total);
}

module_init(button_dev_init);
module_exit(button_dev_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab8 button interrupt driver with event queue for Jetson TX2");
