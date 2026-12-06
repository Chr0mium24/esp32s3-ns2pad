// 模式 1：HORI 式简单 HID 手柄（HORIPAD for Nintendo Switch，VID 0x0F0D PID 0x0092）。
// Switch 1 免握手直接认；NS2 认不认是明天要测的第一件事。
// 输入报告 8 字节、无报告 ID：按键 16 位（Y B A X L R ZL ZR - + LS RS Home Capture）、方向帽（低 4 位，0=上 顺时针，8=居中）、
// LX LY RX RY（0..255，128 居中，Y 向下为大）、1 个厂商字节。
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "np_pad.h"

#define HORI_VID 0x0F0D
#define HORI_PID 0x0092
enum { HORI_REPORT_LEN = 8, HORI_DESC_LEN = 86 };   // 描述符长度：配置描述符里要编译期常量，单测核对

extern const uint8_t hori_report_desc[];
extern const size_t hori_report_desc_len;

void hori_build_report(const np_state *s, uint8_t out[HORI_REPORT_LEN]);
