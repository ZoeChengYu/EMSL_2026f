/*
 * smart_home_drv.c - 阿爾法智慧宅驅動程式 (/dev/smart_home)
 *
 *   硬體：4 顆 LED、伺服馬達（門）
 *   黑盒子：每次 ioctl 都記下時間、輸入的密碼與結果，用 read() 讀出
 *
 * 平台：Jetson TX2 / Linux 4.9 (L4T)
 */
#include <linux/fs.h>
#include <linux/gpio.h>
#include <linux/hrtimer.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/ktime.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/time.h>
#include <linux/timekeeping.h>
#include <linux/uaccess.h>

#include "smart_home_ioctl.h"

/* ---------- 可在 insmod 時修改的設定 ---------- */

static char *vault_pwd = "2026";
module_param(vault_pwd, charp, 0600);
MODULE_PARM_DESC(vault_pwd, "vault password");

static int servo_gpio = 397;  /* J21 Pin 13 */
module_param(servo_gpio, int, 0444);

static int door_closed_us = 1000; /* 關門與開門的 PWM 脈波寬度（微秒） */
static int door_open_us = 2000;
module_param(door_closed_us, int, 0644);
module_param(door_open_us, int, 0644);
static bool close_on_load = true;
module_param(close_on_load, bool, 0444);

static int tz_hours = 8; /* 紀錄時間的時區，台灣為 +8 */
module_param(tz_hours, int, 0644);

/* ---------- 裝置狀態 ---------- */

/* LED1 綠 Pin22、LED2 黃 Pin29、LED3 藍 Pin33、LED4 紅 Pin37 */
static const int led_gpios[4] = { 254, 398, 389, 388 };

static DEFINE_MUTEX(home_lock); /* 保護以下狀態、黑盒子與硬體操作 */
static bool unlocked;

/* ---------- 黑盒子 ---------- */

struct log_entry {
    u64 seq; /* 兩個緩衝區共用的流水號，讀取時用來排順序 */
    time64_t time;
    char op[16];
    char password[MAX_PWD_LEN];
    char result[24];
};

struct log_ring {
    struct log_entry *entries;
    int size;
    u64 total; /* 累計寫入筆數 */
};

/*
 * 安全紀錄與硬體紀錄分開存放。LED 閃爍每秒會產生好幾筆，
 * 放在一起會把「密碼錯誤」這種重要紀錄擠掉。
 */
static struct log_entry safe_entries[64];
static struct log_entry hw_entries[16];
static struct log_ring safe_log = { safe_entries, 64, 0 };
static struct log_ring hw_log = { hw_entries, 16, 0 };
static u64 log_seq;

#define LOG_TEXT_SIZE ((64 + 16) * 112)

struct log_text {
    size_t len;
    char text[LOG_TEXT_SIZE];
};

/* 寫入一筆紀錄，滿了就覆蓋最舊的一筆（呼叫前要先鎖 home_lock） */
static void add_log(struct log_ring *ring, const char *op, const char *password,
                    const char *result)
{
    struct log_entry *e = &ring->entries[ring->total++ % ring->size];
    struct timespec64 now;

    ktime_get_real_ts64(&now);
    e->seq = ++log_seq;
    e->time = now.tv_sec;
    strlcpy(e->op, op, sizeof(e->op));
    strlcpy(e->password, password[0] ? password : "-", sizeof(e->password));
    strlcpy(e->result, result, sizeof(e->result));
}

/* 依時間順序把兩個緩衝區合併成文字，每行：時間 | 操作 | 密碼 | 結果 */
static void format_log(struct log_text *out)
{
    u64 s = safe_log.total > safe_log.size ? safe_log.total - safe_log.size : 0;
    u64 h = hw_log.total > hw_log.size ? hw_log.total - hw_log.size : 0;

    out->len = 0;
    while (s < safe_log.total || h < hw_log.total) {
        struct log_entry *a = &safe_entries[s % safe_log.size];
        struct log_entry *b = &hw_entries[h % hw_log.size];
        struct log_entry *e;
        struct tm t;

        if (h >= hw_log.total || (s < safe_log.total && a->seq < b->seq)) {
            e = a;
            s++;
        } else {
            e = b;
            h++;
        }

        time64_to_tm(e->time, tz_hours * 3600, &t);
        out->len += scnprintf(out->text + out->len, LOG_TEXT_SIZE - out->len,
                              "%04ld-%02d-%02d %02d:%02d:%02d | %s | %s | %s\n",
                              t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                              t.tm_hour, t.tm_min, t.tm_sec,
                              e->op, e->password, e->result);
    }
}

/* ---------- 伺服馬達：每 20 ms 送一個脈波，慢慢轉到目標角度 ---------- */

static struct hrtimer servo_timer;
static int servo_us, servo_target_us;
static int servo_hold;     /* 到位後再送幾個脈波才停，避免馬達抖動 */
static bool servo_high;
static bool servo_running;
static u64 servo_rise_ns;
static unsigned int servo_pulses, servo_last_us;
module_param(servo_pulses, uint, 0444);
module_param(servo_last_us, uint, 0444);
MODULE_PARM_DESC(servo_pulses, "Completed pulses since the last door command");
MODULE_PARM_DESC(servo_last_us, "Last high interval at GPIO writes, in microseconds");

/* 計時器中斷：輪流送出脈波的高電位與低電位 */
static enum hrtimer_restart servo_tick(struct hrtimer *timer)
{
    int next_us;

    servo_high = !servo_high;
    gpio_set_value(servo_gpio, servo_high);
    if (servo_high) {
        servo_rise_ns = ktime_get_ns();
        next_us = servo_us;
    } else {
        WRITE_ONCE(servo_last_us, div_u64(ktime_get_ns() - servo_rise_ns, NSEC_PER_USEC));
        WRITE_ONCE(servo_pulses, servo_pulses + 1);
        next_us = 20000 - servo_us;

        if (servo_us < servo_target_us)
            servo_us = min(servo_us + 20, servo_target_us);
        else if (servo_us > servo_target_us)
            servo_us = max(servo_us - 20, servo_target_us);
        else if (--servo_hold <= 0) {
            WRITE_ONCE(servo_running, false);
            return HRTIMER_NORESTART;
        }
    }

    /* 依實際切換時間排下一個邊緣，避免中斷延遲壓短高電位。 */
    hrtimer_set_expires(timer, ktime_add_us(ktime_get(), next_us));
    return HRTIMER_RESTART;
}

/* 開門或關門，約 1 秒轉到位 */
static int move_door(bool open)
{
    int target = open ? READ_ONCE(door_open_us) : READ_ONCE(door_closed_us);

    if (servo_gpio < 0)
        return -ENODEV;
    if (target < 1000 || target > 2000)
        return -ERANGE;

    hrtimer_cancel(&servo_timer);
    gpio_set_value(servo_gpio, 0);
    servo_target_us = target;
    WRITE_ONCE(servo_pulses, 0);
    WRITE_ONCE(servo_last_us, 0);
    servo_hold = 25;
    servo_high = false;
    WRITE_ONCE(servo_running, true);
    hrtimer_start(&servo_timer, ns_to_ktime(20 * NSEC_PER_MSEC), HRTIMER_MODE_REL);
    return 0;
}

/* ---------- 檔案操作 ---------- */

/* 開啟裝置時，準備一塊放紀錄文字的空間 */
static int home_open(struct inode *inode, struct file *file)
{
    file->private_data = kzalloc(sizeof(struct log_text), GFP_KERNEL);
    return file->private_data ? 0 : -ENOMEM;
}

/* 關閉裝置時釋放空間 */
static int home_release(struct inode *inode, struct file *file)
{
    kfree(file->private_data);
    return 0;
}

/* 讀取黑盒子：從頭讀時重新產生文字，之後接續讀完 */
static ssize_t home_read(struct file *file, char __user *buf, size_t count, loff_t *pos)
{
    struct log_text *log = file->private_data;

    if (*pos == 0) {
        mutex_lock(&home_lock);
        format_log(log);
        mutex_unlock(&home_lock);
    }
    return simple_read_from_buffer(buf, count, pos, log->text, log->len);
}

/* 處理所有控制指令，並把每次操作寫進黑盒子 */
static long home_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
    void __user *user = (void __user *)arg;
    struct vault_request req;
    char text[24];
    int value = 0;
    int i, ret = 0;

    /* 先把使用者傳來的資料複製進核心 */
    if (cmd == IOCTL_CHECK_PWD || cmd == IOCTL_VAULT_UNLOCK) {
        if (copy_from_user(&req, user, sizeof(req)))
            return -EFAULT;
        req.password[MAX_PWD_LEN - 1] = '\0';
    } else if (cmd == IOCTL_SET_DOOR || cmd == IOCTL_SET_LEDS) {
        if (copy_from_user(&value, user, sizeof(value)))
            return -EFAULT;
    }

    mutex_lock(&home_lock);
    switch (cmd) {
    case IOCTL_CHECK_PWD:
        req.result = strcmp(req.password, vault_pwd) ? VAULT_WRONG_PWD : VAULT_OK;
        add_log(&safe_log, "CHECK_PWD", req.password,
                req.result == VAULT_OK ? "OK" : "WRONG_PASSWORD");
        break;

    case IOCTL_VAULT_UNLOCK:
        if (strcmp(req.password, vault_pwd)) {
            req.result = VAULT_WRONG_PWD;
            add_log(&safe_log, "UNLOCK", req.password, "WRONG_PASSWORD");
        } else if (!req.remote_authorized) {
            req.result = VAULT_NO_REMOTE;
            add_log(&safe_log, "UNLOCK", req.password, "NO_REMOTE_AUTH");
        } else if (!req.ai_verified) {
            req.result = VAULT_NO_AI;
            add_log(&safe_log, "UNLOCK", req.password, "AI_NOT_VERIFIED");
        } else if (move_door(true)) {
            req.result = VAULT_SERVO_ERROR;
            add_log(&safe_log, "UNLOCK", req.password, "FAILED:SERVO");
        } else {
            req.result = VAULT_OK;
            unlocked = true;
            add_log(&safe_log, "UNLOCK", req.password, "SUCCESS");
        }
        break;

    case IOCTL_VAULT_LOCK:
        unlocked = false;
        ret = move_door(false);
        add_log(&safe_log, "LOCK", "", ret ? "FAILED:SERVO" : "SUCCESS");
        break;

    case IOCTL_SET_DOOR:
        if (value && !unlocked) { /* 沒通過三重驗證，任何程式都不能開門 */
            add_log(&safe_log, "DOOR_OPEN", "", "DENIED_LOCKED");
            ret = -EPERM;
            break;
        }
        ret = move_door(value);
        add_log(&safe_log, value ? "DOOR_OPEN" : "DOOR_CLOSE", "",
                ret ? "FAILED:SERVO" : "SUCCESS");
        break;

    case IOCTL_SET_LEDS:
        for (i = 0; i < 4; i++)
            gpio_set_value_cansleep(led_gpios[i], (value >> i) & 1);
        scnprintf(text, sizeof(text), "LED=%d%d%d%d", value & 1, (value >> 1) & 1,
                  (value >> 2) & 1, (value >> 3) & 1);
        add_log(&hw_log, "SET_LEDS", "", text);
        break;

    case IOCTL_CLEAR_LOG:
        safe_log.total = 0;
        hw_log.total = 0;
        add_log(&safe_log, "CLEAR_LOG", "", "SUCCESS");
        break;

    default:
        ret = -ENOTTY;
    }
    mutex_unlock(&home_lock);

    /* 把結果送回使用者程式 */
    if (cmd == IOCTL_CHECK_PWD || cmd == IOCTL_VAULT_UNLOCK) {
        if (copy_to_user(user, &req, sizeof(req)))
            return -EFAULT;
    }
    return ret;
}

static const struct file_operations home_fops = {
    .owner = THIS_MODULE,
    .open = home_open,
    .release = home_release,
    .read = home_read,
    .unlocked_ioctl = home_ioctl,
};

static struct miscdevice home_device = {
    .minor = MISC_DYNAMIC_MINOR,
    .name = "smart_home", /* 自動建立 /dev/smart_home */
    .fops = &home_fops,
    .mode = 0666,
};

/* ---------- 載入與卸載 ---------- */

/* 載入驅動：LED 是必要的，其他硬體沒接好就停用該項，不影響其餘功能 */
static int __init home_init(void)
{
    int i, ret;

    if (door_closed_us < 1000 || door_closed_us > 2000 ||
        door_open_us < 1000 || door_open_us > 2000)
        return -ERANGE;

    for (i = 0; i < 4; i++) {
        ret = gpio_request_one(led_gpios[i], GPIOF_OUT_INIT_LOW, "smart_home_led");
        if (ret) {
            pr_err("smart_home: LED gpio %d is busy (%d)\n", led_gpios[i], ret);
            goto free_leds;
        }
    }

    ret = gpio_is_valid(servo_gpio) && servo_gpio != 296 ?
          gpio_request_one(servo_gpio, GPIOF_OUT_INIT_LOW, "smart_home_servo") : -EINVAL;
    if (!ret && gpio_cansleep(servo_gpio)) {
        gpio_free(servo_gpio);
        ret = -EINVAL;
    }
    if (ret) {
        pr_warn("smart_home: servo GPIO %d disabled (%d)\n", servo_gpio, ret);
        servo_gpio = -1;
    }

    hrtimer_init(&servo_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
    servo_timer.function = servo_tick;
    servo_us = door_closed_us;

    ret = misc_register(&home_device);
    if (ret)
        goto free_all;

    mutex_lock(&home_lock);
    if (close_on_load && servo_gpio >= 0)
        move_door(false);
    add_log(&safe_log, "DRIVER_LOAD", "", "SUCCESS");
    mutex_unlock(&home_lock);
    pr_info("smart_home: loaded\n");
    return 0;

free_all:
    if (servo_gpio >= 0)
        gpio_free(servo_gpio);
free_leds:
    while (--i >= 0)
        gpio_free(led_gpios[i]);
    return ret;
}

/* 卸載驅動：停止馬達、關燈、歸還所有腳位 */
static void __exit home_exit(void)
{
    int i;

    misc_deregister(&home_device);
    hrtimer_cancel(&servo_timer);

    for (i = 0; i < 4; i++) {
        gpio_set_value_cansleep(led_gpios[i], 0);
        gpio_free(led_gpios[i]);
    }
    if (servo_gpio >= 0) {
        gpio_set_value(servo_gpio, 0);
        gpio_free(servo_gpio);
    }
    pr_info("smart_home: unloaded\n");
}

module_init(home_init);
module_exit(home_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("EMSL_2026f Group08");
MODULE_DESCRIPTION("Alpha Smart Home: LEDs, door servo and black box");
