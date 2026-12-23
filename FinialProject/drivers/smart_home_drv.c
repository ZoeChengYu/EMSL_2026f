/*
 * smart_home_drv.c - 阿爾法智慧宅驅動程式 (/dev/smart_home)
 *
 *   硬體：4 顆 LED、伺服馬達（門）、蜂鳴器（警報）、DHT11（溫濕度）
 *   黑盒子：每次 ioctl 都記下時間、輸入的密碼與結果，用 read() 讀出
 *
 * 平台：Jetson TX2 / Linux 4.9 (L4T)
 */
#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/gpio.h>
#include <linux/hrtimer.h>
#include <linux/init.h>
#include <linux/irqflags.h>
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
#include <linux/workqueue.h>

#include "smart_home_ioctl.h"

/* ---------- 可在 insmod 時修改的設定 ---------- */

static char *vault_pwd = "2026";
module_param(vault_pwd, charp, 0600);
MODULE_PARM_DESC(vault_pwd, "vault password");

static int servo_gpio = 397;  /* J21 Pin 13 */
static int buzzer_gpio = 296; /* J21 Pin 16 */
static int dht_gpio = 396;    /* J21 Pin 7 */
module_param(servo_gpio, int, 0444);
module_param(buzzer_gpio, int, 0444);
module_param(dht_gpio, int, 0444);

static bool buzzer_active_low; /* 低電位觸發的蜂鳴器模組設為 1 */
module_param(buzzer_active_low, bool, 0444);

static int door_closed_us = 1000; /* 關門與開門的 PWM 脈波寬度（微秒） */
static int door_open_us = 2000;
module_param(door_closed_us, int, 0644);
module_param(door_open_us, int, 0644);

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

/* 計時器中斷：輪流送出脈波的高電位與低電位 */
static enum hrtimer_restart servo_tick(struct hrtimer *timer)
{
    int next_us;

    if (!servo_high) {
        servo_high = true;
        next_us = servo_us;
    } else {
        servo_high = false;
        next_us = 20000 - servo_us;

        if (servo_us < servo_target_us)
            servo_us = min(servo_us + 20, servo_target_us);
        else if (servo_us > servo_target_us)
            servo_us = max(servo_us - 20, servo_target_us);
        else if (--servo_hold <= 0)
            servo_running = false;
    }

    gpio_set_value(servo_gpio, servo_high);
    if (!servo_running)
        return HRTIMER_NORESTART;
    hrtimer_forward_now(timer, ns_to_ktime(next_us * 1000));
    return HRTIMER_RESTART;
}

/* 開門或關門，約 1 秒轉到位 */
static void move_door(bool open)
{
    if (servo_gpio < 0)
        return;

    hrtimer_cancel(&servo_timer);
    gpio_set_value(servo_gpio, 0);
    servo_target_us = open ? door_open_us : door_closed_us;
    servo_hold = 25;
    servo_high = false;
    servo_running = true;
    hrtimer_start(&servo_timer, ns_to_ktime(NSEC_PER_MSEC), HRTIMER_MODE_REL);
}

/* ---------- 蜂鳴器：警報時每 0.25 秒響停一次 ---------- */

static bool buzzer_on;

/* 切換一次響或停，並排定下一次 */
static void buzzer_beep(struct work_struct *work)
{
    buzzer_on = !buzzer_on;
    gpio_set_value_cansleep(buzzer_gpio, buzzer_on != buzzer_active_low);
    schedule_delayed_work(to_delayed_work(work), HZ / 4);
}
static DECLARE_DELAYED_WORK(buzzer_work, buzzer_beep);

/* 開始或停止警報聲 */
static void set_alarm(bool on)
{
    if (buzzer_gpio < 0)
        return;

    cancel_delayed_work_sync(&buzzer_work);
    buzzer_on = false;
    gpio_set_value_cansleep(buzzer_gpio, buzzer_active_low);
    if (on)
        schedule_delayed_work(&buzzer_work, 0);
}

/* ---------- DHT11 溫濕度 ---------- */

/* 等待訊號變成指定電位，回傳等了幾微秒，逾時回傳 -1 */
static int dht_wait(int level)
{
    u64 start = ktime_get_ns();

    while (!!gpio_get_value(dht_gpio) != level) {
        if (ktime_get_ns() - start > 200 * NSEC_PER_USEC)
            return -1;
    }
    return div_u64(ktime_get_ns() - start, NSEC_PER_USEC);
}

/* 讀取一次 DHT11：送出起始訊號，再用高電位長短判斷 40 個位元 */
static int read_dht(struct dht_reading *out)
{
    unsigned long flags;
    u8 data[5] = { 0 };
    int i, high_us = 0;

    if (dht_gpio < 0)
        return -ENODEV;
    if (servo_running) /* 讀取時要關中斷，會讓馬達抖動，等門停了再讀 */
        return -EBUSY;

    gpio_direction_output(dht_gpio, 0);
    msleep(20);
    gpio_direction_input(dht_gpio);

    local_irq_save(flags);
    udelay(10); /* 等上拉電阻把訊號拉高，才不會誤判第一個位元 */
    if (dht_wait(0) < 0 || dht_wait(1) < 0 || dht_wait(0) < 0)
        high_us = -1;
    for (i = 0; i < 40 && high_us >= 0; i++) {
        high_us = dht_wait(1) < 0 ? -1 : dht_wait(0);
        data[i / 8] = (data[i / 8] << 1) | (high_us > 45); /* 0 約 27us、1 約 70us */
    }
    local_irq_restore(flags);

    if (high_us < 0)
        return -ETIMEDOUT;
    if (data[4] != (u8)(data[0] + data[1] + data[2] + data[3]))
        return -EIO;

    out->humidity = data[0];
    out->temperature = data[2];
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
    struct dht_reading dht;
    char text[24];
    int value = 0;
    int i, ret = 0;

    /* 先把使用者傳來的資料複製進核心 */
    if (cmd == IOCTL_CHECK_PWD || cmd == IOCTL_VAULT_UNLOCK) {
        if (copy_from_user(&req, user, sizeof(req)))
            return -EFAULT;
        req.password[MAX_PWD_LEN - 1] = '\0';
    } else if (cmd == IOCTL_SET_DOOR || cmd == IOCTL_SET_ALARM || cmd == IOCTL_SET_LEDS) {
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
        } else {
            req.result = VAULT_OK;
            unlocked = true;
            move_door(true);
            add_log(&safe_log, "UNLOCK", req.password, "SUCCESS");
        }
        break;

    case IOCTL_VAULT_LOCK:
        unlocked = false;
        move_door(false);
        add_log(&safe_log, "LOCK", "", "SUCCESS");
        break;

    case IOCTL_SET_DOOR:
        if (value && !unlocked) { /* 沒通過三重驗證，任何程式都不能開門 */
            add_log(&safe_log, "DOOR_OPEN", "", "DENIED_LOCKED");
            ret = -EPERM;
            break;
        }
        move_door(value);
        add_log(&safe_log, value ? "DOOR_OPEN" : "DOOR_CLOSE", "", "SUCCESS");
        break;

    case IOCTL_SET_ALARM:
        set_alarm(value);
        add_log(&safe_log, value ? "ALARM_ON" : "ALARM_OFF", "", "SUCCESS");
        break;

    case IOCTL_SET_LEDS:
        for (i = 0; i < 4; i++)
            gpio_set_value_cansleep(led_gpios[i], (value >> i) & 1);
        scnprintf(text, sizeof(text), "LED=%d%d%d%d", value & 1, (value >> 1) & 1,
                  (value >> 2) & 1, (value >> 3) & 1);
        add_log(&hw_log, "SET_LEDS", "", text);
        break;

    case IOCTL_READ_DHT:
        ret = read_dht(&dht);
        if (ret == 0)
            scnprintf(text, sizeof(text), "%d%% %dC", dht.humidity, dht.temperature);
        else
            scnprintf(text, sizeof(text), "FAILED(%d)", ret);
        add_log(&hw_log, "READ_DHT", "", text);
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
    } else if (cmd == IOCTL_READ_DHT && ret == 0) {
        if (copy_to_user(user, &dht, sizeof(dht)))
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

    for (i = 0; i < 4; i++) {
        ret = gpio_request_one(led_gpios[i], GPIOF_OUT_INIT_LOW, "smart_home_led");
        if (ret) {
            pr_err("smart_home: LED gpio %d is busy (%d)\n", led_gpios[i], ret);
            goto free_leds;
        }
    }

    if (gpio_request_one(servo_gpio, GPIOF_OUT_INIT_LOW, "smart_home_servo")) {
        pr_warn("smart_home: servo disabled\n");
        servo_gpio = -1;
    }
    if (gpio_request_one(buzzer_gpio, buzzer_active_low ? GPIOF_OUT_INIT_HIGH : GPIOF_OUT_INIT_LOW,
                         "smart_home_buzzer")) {
        pr_warn("smart_home: buzzer disabled\n");
        buzzer_gpio = -1;
    }
    if (gpio_request_one(dht_gpio, GPIOF_IN, "smart_home_dht")) {
        pr_warn("smart_home: DHT11 disabled\n");
        dht_gpio = -1;
    }

    hrtimer_init(&servo_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
    servo_timer.function = servo_tick;
    servo_us = door_closed_us;

    ret = misc_register(&home_device);
    if (ret)
        goto free_all;

    mutex_lock(&home_lock);
    move_door(false);
    add_log(&safe_log, "DRIVER_LOAD", "", "SUCCESS");
    mutex_unlock(&home_lock);
    pr_info("smart_home: loaded\n");
    return 0;

free_all:
    if (servo_gpio >= 0)
        gpio_free(servo_gpio);
    if (buzzer_gpio >= 0)
        gpio_free(buzzer_gpio);
    if (dht_gpio >= 0)
        gpio_free(dht_gpio);
free_leds:
    while (--i >= 0)
        gpio_free(led_gpios[i]);
    return ret;
}

/* 卸載驅動：停止馬達與警報、關燈、歸還所有腳位 */
static void __exit home_exit(void)
{
    int i;

    misc_deregister(&home_device);
    hrtimer_cancel(&servo_timer);
    set_alarm(false);

    for (i = 0; i < 4; i++) {
        gpio_set_value_cansleep(led_gpios[i], 0);
        gpio_free(led_gpios[i]);
    }
    if (servo_gpio >= 0) {
        gpio_set_value(servo_gpio, 0);
        gpio_free(servo_gpio);
    }
    if (buzzer_gpio >= 0)
        gpio_free(buzzer_gpio);
    if (dht_gpio >= 0)
        gpio_free(dht_gpio);
    pr_info("smart_home: unloaded\n");
}

module_init(home_init);
module_exit(home_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("EMSL_2026f Group08");
MODULE_DESCRIPTION("Alpha Smart Home: LEDs, door servo, buzzer, DHT11 and black box");
