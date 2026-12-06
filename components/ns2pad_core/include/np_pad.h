// 手柄状态的公共表示：按键用 Switch Pro 手柄 0x30 报告里那 3 个按键字节的位序（右、中、左，小端拼成 24 位），
// 这样 Pro 模式直接拆字节，HORI 模式再重排。纯 C，无平台依赖。
#pragma once
#include <stdint.h>

enum {
    NP_Y = 1u << 0, NP_X = 1u << 1, NP_B = 1u << 2, NP_A = 1u << 3,
    NP_R = 1u << 6, NP_ZR = 1u << 7,
    NP_MINUS = 1u << 8, NP_PLUS = 1u << 9, NP_RS = 1u << 10, NP_LS = 1u << 11,
    NP_HOME = 1u << 12, NP_CAPTURE = 1u << 13,
    NP_DOWN = 1u << 16, NP_UP = 1u << 17, NP_RIGHT = 1u << 18, NP_LEFT = 1u << 19,
    NP_L = 1u << 22, NP_ZL = 1u << 23,
};

typedef struct {
    uint32_t buttons;          // NP_*
    uint8_t lx, ly, rx, ry;    // 0..255，128 居中；上、右为大（DSU 原样）
    float acc[3];              // DSU 原样：G
    float gyro[3];             // DSU 原样：度/秒
    int has_motion;            // 服务端有没有发陀螺仪
    int connected;             // DSU 槽位是否连着手柄
} np_state;

static inline void np_state_neutral(np_state *s) {
    *s = (np_state){0};
    s->lx = s->ly = s->rx = s->ry = 128;
}

// Minus+Plus 同时按住 → Home（pad2dsu 不发 PS 键，没有别的路子按 Home）。组合生效时吞掉 Minus/Plus
static inline uint32_t np_home_combo(uint32_t b) {
    if ((b & (NP_MINUS | NP_PLUS)) == (NP_MINUS | NP_PLUS)) b = (b & ~(uint32_t)(NP_MINUS | NP_PLUS)) | NP_HOME;
    return b;
}
