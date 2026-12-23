/* smart_home_ioctl.h - 驅動程式與 Qt 程式共用的 ioctl 指令 */
#ifndef SMART_HOME_IOCTL_H
#define SMART_HOME_IOCTL_H

#ifdef __KERNEL__
#include <linux/ioctl.h>
#include <linux/types.h>
#else
#include <stdint.h>
#include <sys/ioctl.h>
#endif

#define MAX_PWD_LEN 32

/* 解鎖請求：密碼、授權、AI 驗證三項都要通過 */
struct vault_request {
    char password[MAX_PWD_LEN];
    uint8_t remote_authorized;
    uint8_t ai_verified;
    int32_t result; /* 驅動程式填入 VAULT_* */
};

/* DHT11 的濕度（%）與溫度（攝氏） */
struct dht_reading {
    int32_t humidity;
    int32_t temperature;
};

#define VAULT_OK          0
#define VAULT_WRONG_PWD  -1
#define VAULT_NO_REMOTE  -2
#define VAULT_NO_AI      -3

#define IOCTL_CHECK_PWD    _IOWR('S', 1, struct vault_request) /* 只檢查密碼，不會解鎖 */
#define IOCTL_VAULT_UNLOCK _IOWR('S', 2, struct vault_request) /* 解鎖並開門 */
#define IOCTL_VAULT_LOCK   _IO('S', 3)                         /* 關門並上鎖 */
#define IOCTL_SET_DOOR     _IOW('S', 4, int32_t)               /* 1 開門、0 關門 */
#define IOCTL_SET_ALARM    _IOW('S', 5, int32_t)               /* 1 響、0 停 */
#define IOCTL_SET_LEDS     _IOW('S', 6, uint32_t)              /* bit0~3 = LED1~4 */
#define IOCTL_READ_DHT     _IOR('S', 7, struct dht_reading)
#define IOCTL_CLEAR_LOG    _IO('S', 8)

#endif
