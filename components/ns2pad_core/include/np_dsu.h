// DSU（cemuhook）客户端的纯协议部分：订阅请求、0x100003 震动包、服务端数据包解析。
// 线格式和 nxnative 的 pad_dsu.h 一致（照它的字段布局写）：16 字节头（"DSUC"/"DSUS"、协议 1001、头之后的长度、
// 整包 CRC-32（自身字段清零计算）、发送者 id），然后 4 字节消息类型和负载。服务端每个样本 80 字节。
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "np_pad.h"

enum {
    DSU_PORT = 26760, DSU_PROTOCOL = 1001, DSU_HEADER = 16, DSU_SAMPLE = 80,
    DSU_MSG_DATA = 0x100002, DSU_MSG_RUMBLE = 0x100003,
    DSU_REQUEST = DSU_HEADER + 4 + 8,          // 28
    DSU_RUMBLE = DSU_HEADER + 4 + 8 + 16,      // 44
};

uint32_t dsu_crc32(const uint8_t *p, size_t n);
// 按槽位订阅数据（每秒发一次，pad2dsu 10 s 收不到就把订阅者踢掉）
size_t dsu_build_request(uint8_t out[DSU_REQUEST], int slot, uint32_t client_id);
// 震动回传：槽位头之后 4 个 float，左强度、左锐度、右强度、右锐度（0..1）
size_t dsu_build_rumble(uint8_t out[DSU_RUMBLE], int slot, uint32_t client_id, const float intensity[2], const float sharpness[2]);
// 服务端包 → 状态。返回 1 = 合法的 pad data 包（CRC 对），0 = 其它/损坏。number 可为 NULL
// 面键按位置：圆（右）→A、叉（下）→B、三角（上）→X、方（左）→Y；PS → Home，触摸板按下 → Capture
int dsu_parse(const uint8_t *p, size_t n, np_state *s, int *slot, uint32_t *number);
