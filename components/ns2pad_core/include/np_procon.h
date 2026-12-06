// 模式 2：有线 Switch Pro 手柄（VID 0x057E PID 0x2009）。纯协议状态机，不碰 USB 栈：
//   主机 OUT 报告 → procon_handle_out() → 排队的 IN 回复 → procon_pop_reply()
//   周期输入 → procon_build_input()（0x30 全量报告，含 3 帧 IMU）
// 协议要点（社区逆向资料：dekuNukem Nintendo_Switch_Reverse_Engineering、Linux hid-nintendo；这里自己实现）：
//   0x80 0x01 状态/MAC  → 0x81 0x01 0x00 0x03 <MAC 反序>
//   0x80 0x02 握手      → 0x81 0x02
//   0x80 0x03 波特率    → 0x81 0x03
//   0x80 0x04 仅 HID    → 开始推 0x30，不回复；0x80 0x05 → 停推
//   0x01 子命令（字节 1 计数，2..9 震动，10 子命令号，11.. 参数）→ 0x21 回复（带当前输入 + ACK + 子命令号 + 数据）
//   0x10 仅震动（2..9）
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "np_pad.h"

#define PROCON_VID 0x057E
#define PROCON_PID 0x2009
enum { PROCON_REPORT_LEN = 64, PROCON_QUEUE = 8, PROCON_DESC_LEN = 203 };

extern const uint8_t procon_report_desc[];
extern const size_t procon_report_desc_len;

// 有符号轴置换：out[i] = sign[i] * in[axis[i]]，由 "x,y,-z" 这样的串解析
typedef struct { int8_t axis[3], sign[3]; } np_axis_map;
int np_axis_map_parse(np_axis_map *m, const char *spec);   // 1 成功；失败时置为恒等并返回 0
void np_axis_map_apply(const np_axis_map *m, const float in[3], float out[3]);

typedef struct {
    float intensity[2], sharpness[2];   // 左、右马达；0..1，给 pad2dsu 的 Core Haptics 用
} np_rumble;

typedef struct {
    uint8_t mac[6];          // 大端（设备信息里的顺序）
    uint8_t timer;
    uint8_t battery;         // 0x30/0x21 第 2 字节：高 4 位电量，bit4 充电，bit0 USB 供电
    int hid_only;            // 收到 0x80 0x04
    uint8_t input_mode;      // 子命令 0x03 设的模式（0x30 = 全量）
    int imu_enabled;
    uint8_t player_lights;
    np_axis_map acc_map, gyro_map;      // DSU 帧 → Pro 手柄原始 IMU 帧

    uint8_t queue[PROCON_QUEUE][PROCON_REPORT_LEN];
    int q_head, q_count;

    np_rumble rumble;
    uint32_t rumble_seq;     // 每收到一次震动数据加一
    uint32_t out_reports;    // 收到的 OUT 报告数（诊断用）
    uint8_t last_cmd[2];     // 最近一条 OUT 的前两个字节（诊断用）
} procon;

void procon_init(procon *p, const uint8_t mac[6], const char *acc_map, const char *gyro_map);
void procon_handle_out(procon *p, const uint8_t *buf, size_t len, const np_state *st);
int procon_pop_reply(procon *p, uint8_t out[PROCON_REPORT_LEN]);   // 1 = 取出一条
int procon_streaming(const procon *p);                                // 是否该周期推 0x30
void procon_build_input(procon *p, const np_state *st, uint8_t out[PROCON_REPORT_LEN]);

// 以下导出给单元测试
void procon_pack_stick(uint8_t out[3], uint16_t x, uint16_t y);
uint16_t procon_stick_axis(uint8_t v);   // DSU 0..255 → 12 位（中心 0x800，±0x600）
size_t procon_spi_read(uint32_t addr, uint8_t len, uint8_t *out);
// 一个马达的 4 字节 HD 震动 → 强度（0..1）、锐度（0..1）
void procon_rumble_decode(const uint8_t d[4], float *intensity, float *sharpness);
