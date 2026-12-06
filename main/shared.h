// 网络任务和 USB 任务之间共享的状态
#pragma once
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "np_pad.h"
#include "np_procon.h"

typedef enum { MODE_HORI = 0, MODE_PROCON = 1 } pad_mode;

typedef struct {
    portMUX_TYPE lock;
    np_state pad;              // 最新输入（已经过 Home 组合键处理；超时会被复位成中性）
    int64_t pad_us;            // 最近一次收到 DSU 包的时间
    uint32_t dsu_packets;
    np_rumble rumble;          // Pro 模式下 USB 收到的最新震动
    uint32_t rumble_seq;
    int wifi_up;
    int usb_mounted;
    int usb_streaming;         // Pro：握手完、在推 0x30；HORI：已挂载
    int mode_window;           // 开机 3 秒内：可以按 BOOT 切模式
} shared_t;

extern shared_t g_shared;
extern pad_mode g_mode;

static inline np_state shared_get_pad(void) {
    np_state s;
    taskENTER_CRITICAL(&g_shared.lock);
    s = g_shared.pad;
    taskEXIT_CRITICAL(&g_shared.lock);
    return s;
}

void usb_pad_start(pad_mode mode);
void net_dsu_start(void);
void status_led_start(void);
void netlog_install(void);
void netctl_start(void);
void ns2pad_set_mode_and_reboot(pad_mode m);
