/*
 * smart_home_ioctl.h - Shared IOCTL interface between smart_home_drv.ko and User Space
 *
 * Used by both Kernel Space (smart_home_drv.c) and User Space (Qt app / test_cli).
 */
#ifndef SMART_HOME_IOCTL_H
#define SMART_HOME_IOCTL_H

#ifdef __KERNEL__
#include <linux/ioctl.h>
#include <linux/types.h>
#else
#include <sys/ioctl.h>
#include <stdint.h>
#endif

#define SMART_HOME_MAGIC 'S'

#define MAX_PWD_LEN 32

/* Request payload for vault unlock / lock / status operations */
struct vault_ioctl_req {
    char password[MAX_PWD_LEN]; /* Input password from user */
    uint8_t remote_authorized;  /* 1 if remote web "Authorize" was confirmed */
    uint8_t ai_verified;        /* 1 if AI camera verified badge & no intrusion */
    int32_t result;             /* Output: 0 = success, <0 = error code */
};

/* IOCTL commands */
#define IOCTL_VAULT_UNLOCK   _IOWR(SMART_HOME_MAGIC, 1, struct vault_ioctl_req)
#define IOCTL_VAULT_LOCK     _IO(SMART_HOME_MAGIC,   2)
#define IOCTL_SET_LED_MASK   _IOW(SMART_HOME_MAGIC,  3, uint32_t)
#define IOCTL_GET_LED_MASK   _IOR(SMART_HOME_MAGIC,  4, uint32_t)
#define IOCTL_CLEAR_LOG      _IO(SMART_HOME_MAGIC,   5)

/* Vault unlock result codes */
#define VAULT_RES_OK              0
#define VAULT_RES_WRONG_PWD      -1
#define VAULT_RES_NO_REMOTE_AUTH -2
#define VAULT_RES_AI_DENIED      -3

#endif /* SMART_HOME_IOCTL_H */
