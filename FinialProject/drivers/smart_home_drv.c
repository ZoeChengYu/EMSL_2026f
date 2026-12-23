/*
 * smart_home_drv.c - Alpha Smart Home Kernel Driver (/dev/smart_home)
 *
 * Features:
 *   1. Controls 4 LEDs on Jetson TX2 J21 header via GPIO sysfs:
 *        LED1 (Green)  -> GPIO 254 (Pin 22)
 *        LED2 (Yellow) -> GPIO 398 (Pin 29)
 *        LED3 (Blue)   -> GPIO 389 (Pin 33)
 *        LED4 (Red)    -> GPIO 388 (Pin 37)
 *   2. IOCTL interface (smart_home_ioctl.h):
 *        - IOCTL_VAULT_UNLOCK: verifies password + remote_authorized + ai_verified
 *        - IOCTL_VAULT_LOCK:   locks vault and logs event
 *        - IOCTL_SET_LED_MASK: sets 4-bit LED state mask
 *        - IOCTL_GET_LED_MASK: reads current 4-bit LED state mask
 *        - IOCTL_CLEAR_LOG:    clears the kernel black-box ring buffer
 *   3. "Black Box" Kernel Ring Buffer:
 *        Every ioctl operation automatically records:
 *          [Timestamp (UTC/Epoch + readable)] | Op | Password | Result
 *        into a mutex-protected kernel ring buffer.
 *   4. read() operation:
 *        Allows User Space (Qt System Log / cat /dev/smart_home) to read
 *        all recorded black-box audit entries safely.
 *
 * Target: NVIDIA Jetson TX2 / Linux 4.9 L4T
 */

#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/mutex.h>
#include <linux/time.h>
#include <linux/timekeeping.h>

#include "smart_home_ioctl.h"

#define DEVICE_NAME "smart_home"
#define NUM_LEDS    4
#define LOG_CAP     64
#define LOG_LINE_LEN 128

/* Default vault password (can also be overridden via module param) */
static char *vault_pwd = "2026";
module_param(vault_pwd, charp, 0644);
MODULE_PARM_DESC(vault_pwd, "Vault unlock password (default: 2026)");

/* GPIO sysfs paths */
#define GPIO_EXPORT_PATH     "/sys/class/gpio/export"
#define GPIO_UNEXPORT_PATH   "/sys/class/gpio/unexport"
#define GPIO_DIR_FMT         "/sys/class/gpio/gpio%d/direction"
#define GPIO_VAL_FMT         "/sys/class/gpio/gpio%d/value"

static const int led_gpios[NUM_LEDS] = { 254, 398, 389, 388 };

static int major;
static struct file *gpio_val_fp[NUM_LEDS];
static int gpio_owned[NUM_LEDS];
static uint32_t current_led_mask = 0;
static int vault_unlocked = 0;

/* Black Box Ring Buffer */
struct blackbox_entry {
    struct timespec64 ts;
    char op[24];
    char password[MAX_PWD_LEN];
    char result[32];
};

static struct blackbox_entry log_ring[LOG_CAP];
static int log_head = 0;   /* next write index */
static int log_count = 0;  /* number of valid entries (<= LOG_CAP) */
static DEFINE_MUTEX(drv_mutex);

/* Per-open read buffer snapshot */
struct smart_home_priv {
    char *read_buf;
    size_t read_len;
    size_t read_pos;
};

/* ------------------------------------------------------------------ */
/*  Kernel-space sysfs GPIO helpers (Linux 4.9)                       */
/* ------------------------------------------------------------------ */

static int sysfs_write_str(const char *path, const char *val, size_t len)
{
    struct file *fp;
    loff_t pos = 0;
    mm_segment_t old_fs;
    ssize_t ret;

    fp = filp_open(path, O_WRONLY, 0);
    if (IS_ERR(fp))
        return PTR_ERR(fp);

    old_fs = get_fs();
    set_fs(KERNEL_DS);
    ret = vfs_write(fp, (const char __user *)val, len, &pos);
    set_fs(old_fs);

    filp_close(fp, NULL);
    return (ret == (ssize_t)len) ? 0 : (ret < 0 ? (int)ret : -EIO);
}

static int gpio_write_value(int led_idx, int value)
{
    char ch = value ? '1' : '0';
    loff_t pos = 0;
    mm_segment_t old_fs;
    ssize_t ret;

    if (!gpio_val_fp[led_idx])
        return -ENODEV;

    vfs_llseek(gpio_val_fp[led_idx], 0, SEEK_SET);

    old_fs = get_fs();
    set_fs(KERNEL_DS);
    ret = vfs_write(gpio_val_fp[led_idx], (const char __user *)&ch, 1, &pos);
    set_fs(old_fs);

    return (ret == 1) ? 0 : (ret < 0 ? (int)ret : -EIO);
}

static void apply_led_mask_locked(uint32_t mask)
{
    int i;
    current_led_mask = mask & 0x0F;
    for (i = 0; i < NUM_LEDS; i++) {
        if (gpio_val_fp[i])
            gpio_write_value(i, (current_led_mask >> i) & 1);
    }
}

static int export_gpio(int gpio)
{
    char num[8];
    int len = scnprintf(num, sizeof(num), "%d", gpio);
    return sysfs_write_str(GPIO_EXPORT_PATH, num, len);
}

static void unexport_gpio(int gpio)
{
    char num[8];
    int len = scnprintf(num, sizeof(num), "%d", gpio);
    sysfs_write_str(GPIO_UNEXPORT_PATH, num, len);
}

static int set_gpio_direction(int gpio, const char *dir)
{
    char path[64];
    scnprintf(path, sizeof(path), GPIO_DIR_FMT, gpio);
    return sysfs_write_str(path, dir, strlen(dir));
}

static struct file *open_gpio_value(int gpio)
{
    char path[64];
    scnprintf(path, sizeof(path), GPIO_VAL_FMT, gpio);
    return filp_open(path, O_RDWR, 0);
}

/* ------------------------------------------------------------------ */
/*  Black Box logging                                                 */
/* ------------------------------------------------------------------ */

static void blackbox_record_locked(const char *op, const char *pwd, const char *res)
{
    struct blackbox_entry *e = &log_ring[log_head];
    ktime_get_real_ts64(&e->ts);

    strlcpy(e->op, op ? op : "UNKNOWN", sizeof(e->op));
    strlcpy(e->password, (pwd && pwd[0]) ? pwd : "-", sizeof(e->password));
    strlcpy(e->result, res ? res : "UNKNOWN", sizeof(e->result));

    log_head = (log_head + 1) % LOG_CAP;
    if (log_count < LOG_CAP)
        log_count++;

    pr_info("smart_home [BLACKBOX] ts=%lld.%03ld op=%s pwd=%s result=%s\n",
            (long long)e->ts.tv_sec, e->ts.tv_nsec / 1000000L,
            e->op, e->password, e->result);
}

/* ------------------------------------------------------------------ */
/*  File Operations                                                   */
/* ------------------------------------------------------------------ */

static int smart_home_open(struct inode *inode, struct file *filp)
{
    struct smart_home_priv *priv;
    priv = kzalloc(sizeof(*priv), GFP_KERNEL);
    if (!priv)
        return -ENOMEM;
    filp->private_data = priv;
    return 0;
}

static int smart_home_release(struct inode *inode, struct file *filp)
{
    struct smart_home_priv *priv = filp->private_data;
    if (priv) {
        kfree(priv->read_buf);
        kfree(priv);
    }
    return 0;
}

/*
 * read() - Snapshot the Black Box Kernel Ring Buffer and return formatted
 *          lines to User Space:
 *          "YYYY-MM-DD HH:MM:SS.mmm | OP | PWD:... | RESULT\n"
 */
static ssize_t smart_home_read(struct file *filp, char __user *buf,
                               size_t count, loff_t *f_pos)
{
    struct smart_home_priv *priv = filp->private_data;
    ssize_t to_copy;

    if (!priv)
        return -EINVAL;

    /* Build snapshot on first read (when read_pos == 0 and read_buf == NULL) */
    if (!priv->read_buf) {
        size_t alloc_sz = LOG_CAP * LOG_LINE_LEN + 64;
        char *kbuf = kmalloc(alloc_sz, GFP_KERNEL);
        size_t offset = 0;
        int i, start_idx;

        if (!kbuf)
            return -ENOMEM;

        mutex_lock(&drv_mutex);
        if (log_count == 0) {
            offset += scnprintf(kbuf + offset, alloc_sz - offset,
                                "(No black-box records yet)\n");
        } else {
            start_idx = (log_head - log_count + LOG_CAP) % LOG_CAP;
            for (i = 0; i < log_count; i++) {
                int idx = (start_idx + i) % LOG_CAP;
                struct blackbox_entry *e = &log_ring[idx];
                struct tm tm_val;
                time64_to_tm(e->ts.tv_sec, 0, &tm_val);

                offset += scnprintf(
                    kbuf + offset, alloc_sz - offset,
                    "%04ld-%02d-%02d %02d:%02d:%02d.%03ld UTC | %-12s | PWD:%-10s | %s\n",
                    tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday,
                    tm_val.tm_hour, tm_val.tm_min, tm_val.tm_sec,
                    e->ts.tv_nsec / 1000000L,
                    e->op, e->password, e->result);
                if (offset >= alloc_sz - 1)
                    break;
            }
        }
        mutex_unlock(&drv_mutex);

        priv->read_buf = kbuf;
        priv->read_len = offset;
        priv->read_pos = 0;
    }

    if (priv->read_pos >= priv->read_len) {
        /* Reset for next read cycle if caller re-reads from offset 0 */
        kfree(priv->read_buf);
        priv->read_buf = NULL;
        priv->read_len = 0;
        priv->read_pos = 0;
        return 0;
    }

    to_copy = min(count, priv->read_len - priv->read_pos);
    if (copy_to_user(buf, priv->read_buf + priv->read_pos, to_copy))
        return -EFAULT;

    priv->read_pos += to_copy;
    *f_pos += to_copy;
    return to_copy;
}

/*
 * write() - Optional compatibility: "LED1 on", "LED2 off", etc.
 */
static ssize_t smart_home_write(struct file *filp, const char __user *buf,
                                size_t count, loff_t *f_pos)
{
    char kbuf[32];
    int led_num = 0;
    uint32_t new_mask;

    if (count == 0 || count >= sizeof(kbuf))
        return -EINVAL;
    if (copy_from_user(kbuf, buf, count))
        return -EFAULT;
    kbuf[count] = '\0';
    if (count > 0 && kbuf[count - 1] == '\n')
        kbuf[count - 1] = '\0';

    if (strncmp(kbuf, "LED", 3) == 0 && kbuf[3] >= '1' && kbuf[3] <= '4') {
        led_num = kbuf[3] - '1';
        mutex_lock(&drv_mutex);
        new_mask = current_led_mask;
        if (strstr(kbuf, "on") != NULL)
            new_mask |= (1U << led_num);
        else if (strstr(kbuf, "off") != NULL)
            new_mask &= ~(1U << led_num);
        apply_led_mask_locked(new_mask);
        mutex_unlock(&drv_mutex);
        return count;
    }

    return -EINVAL;
}

/*
 * ioctl() - Hardware control + Vault verification + Black Box logging
 */
static long smart_home_ioctl(struct file *filp, unsigned int cmd,
                             unsigned long arg)
{
    struct vault_ioctl_req req;
    uint32_t mask = 0;
    char mask_str[16];

    switch (cmd) {
    case IOCTL_VAULT_UNLOCK:
        if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
            return -EFAULT;
        req.password[MAX_PWD_LEN - 1] = '\0';

        mutex_lock(&drv_mutex);
        if (strcmp(req.password, vault_pwd) != 0) {
            req.result = VAULT_RES_WRONG_PWD;
            blackbox_record_locked("VAULT_UNLOCK", req.password, "FAIL_WRONG_PWD");
        } else if (!req.remote_authorized) {
            req.result = VAULT_RES_NO_REMOTE_AUTH;
            blackbox_record_locked("VAULT_UNLOCK", req.password, "FAIL_NO_REMOTE");
        } else if (!req.ai_verified) {
            req.result = VAULT_RES_AI_DENIED;
            blackbox_record_locked("VAULT_UNLOCK", req.password, "FAIL_AI_DENIED");
        } else {
            req.result = VAULT_RES_OK;
            vault_unlocked = 1;
            /* Turn on LED1 (Green) + LED3 (Blue) on unlock */
            apply_led_mask_locked((current_led_mask & ~0x0A) | 0x05);
            blackbox_record_locked("VAULT_UNLOCK", req.password, "SUCCESS");
        }
        mutex_unlock(&drv_mutex);

        if (copy_to_user((void __user *)arg, &req, sizeof(req)))
            return -EFAULT;
        return 0;

    case IOCTL_VAULT_LOCK:
        mutex_lock(&drv_mutex);
        vault_unlocked = 0;
        apply_led_mask_locked((current_led_mask & ~0x04) | 0x01); /* LED3 off, LED1 on */
        blackbox_record_locked("VAULT_LOCK", "-", "LOCKED");
        mutex_unlock(&drv_mutex);
        return 0;

    case IOCTL_SET_LED_MASK:
        if (copy_from_user(&mask, (void __user *)arg, sizeof(mask)))
            return -EFAULT;
        mutex_lock(&drv_mutex);
        apply_led_mask_locked(mask);
        scnprintf(mask_str, sizeof(mask_str), "MASK=0x%X", mask & 0x0F);
        blackbox_record_locked("LED_CTRL", "-", mask_str);
        mutex_unlock(&drv_mutex);
        return 0;

    case IOCTL_GET_LED_MASK:
        mutex_lock(&drv_mutex);
        mask = current_led_mask;
        mutex_unlock(&drv_mutex);
        if (copy_to_user((void __user *)arg, &mask, sizeof(mask)))
            return -EFAULT;
        return 0;

    case IOCTL_CLEAR_LOG:
        mutex_lock(&drv_mutex);
        log_head = 0;
        log_count = 0;
        blackbox_record_locked("CLEAR_LOG", "-", "LOG_CLEARED");
        mutex_unlock(&drv_mutex);
        return 0;

    default:
        return -ENOTTY;
    }
}

static const struct file_operations smart_home_fops = {
    .owner          = THIS_MODULE,
    .open           = smart_home_open,
    .release        = smart_home_release,
    .read           = smart_home_read,
    .write          = smart_home_write,
    .unlocked_ioctl = smart_home_ioctl,
};

/* ------------------------------------------------------------------ */
/*  Module init & exit                                                */
/* ------------------------------------------------------------------ */

static int __init smart_home_init(void)
{
    int i, ret;

    major = register_chrdev(0, DEVICE_NAME, &smart_home_fops);
    if (major < 0) {
        pr_err("smart_home: register_chrdev failed (%d)\n", major);
        return major;
    }

    for (i = 0; i < NUM_LEDS; i++) {
        ret = export_gpio(led_gpios[i]);
        if (ret == 0) {
            gpio_owned[i] = 1;
        } else if (ret == -EBUSY) {
            gpio_owned[i] = 0;
        } else {
            pr_warn("smart_home: export gpio %d failed (%d), continuing in soft mode\n",
                    led_gpios[i], ret);
            gpio_val_fp[i] = NULL;
            continue;
        }

        set_gpio_direction(led_gpios[i], "out");
        gpio_val_fp[i] = open_gpio_value(led_gpios[i]);
        if (IS_ERR(gpio_val_fp[i])) {
            pr_warn("smart_home: open gpio %d value failed\n", led_gpios[i]);
            gpio_val_fp[i] = NULL;
        } else {
            gpio_write_value(i, 0);
        }
    }

    mutex_lock(&drv_mutex);
    blackbox_record_locked("DRV_INIT", "-", "READY");
    mutex_unlock(&drv_mutex);

    pr_info("smart_home: loaded, major=%d (mknod /dev/%s c %d 0)\n",
            major, DEVICE_NAME, major);
    return 0;
}

static void __exit smart_home_exit(void)
{
    int i;

    mutex_lock(&drv_mutex);
    apply_led_mask_locked(0);
    mutex_unlock(&drv_mutex);

    for (i = 0; i < NUM_LEDS; i++) {
        if (gpio_val_fp[i]) {
            filp_close(gpio_val_fp[i], NULL);
            gpio_val_fp[i] = NULL;
        }
        if (gpio_owned[i]) {
            unexport_gpio(led_gpios[i]);
            gpio_owned[i] = 0;
        }
    }

    unregister_chrdev(major, DEVICE_NAME);
    pr_info("smart_home: unloaded\n");
}

module_init(smart_home_init);
module_exit(smart_home_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("EMSL_2026f Group08");
MODULE_DESCRIPTION("Alpha Smart Home LED + Vault IOCTL + Black Box Kernel Driver");
