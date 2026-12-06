#include "np_hori.h"

const uint8_t hori_report_desc[] = {
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x05,        // Usage (Game Pad)
    0xA1, 0x01,        // Collection (Application)
    0x15, 0x00, 0x25, 0x01, 0x35, 0x00, 0x45, 0x01,
    0x75, 0x01, 0x95, 0x10,             //   16 个 1 位按键
    0x05, 0x09, 0x19, 0x01, 0x29, 0x10,
    0x81, 0x02,
    0x05, 0x01, 0x25, 0x07, 0x46, 0x3B, 0x01,
    0x75, 0x04, 0x95, 0x01, 0x65, 0x14, // 方向帽 4 位，单位：度
    0x09, 0x39, 0x81, 0x42,
    0x65, 0x00, 0x95, 0x01, 0x81, 0x01, //   4 位填充
    0x26, 0xFF, 0x00, 0x46, 0xFF, 0x00,
    0x09, 0x30, 0x09, 0x31, 0x09, 0x32, 0x09, 0x35,
    0x75, 0x08, 0x95, 0x04, 0x81, 0x02, //   X Y Z Rz
    0x06, 0x00, 0xFF, 0x09, 0x20, 0x95, 0x01, 0x81, 0x02,  // 厂商字节
    0x0A, 0x21, 0x26, 0x95, 0x08, 0x91, 0x02,              // 8 字节输出报告（主机不用，照原样声明）
    0xC0,
};
const size_t hori_report_desc_len = sizeof hori_report_desc;

static uint8_t hat(uint32_t b) {
    int up = !!(b & NP_UP), down = !!(b & NP_DOWN), left = !!(b & NP_LEFT), right = !!(b & NP_RIGHT);
    if (up && down) up = down = 0;
    if (left && right) left = right = 0;
    if (up) return right ? 1 : left ? 7 : 0;
    if (down) return right ? 3 : left ? 5 : 4;
    if (right) return 2;
    if (left) return 6;
    return 8;
}

void hori_build_report(const np_state *s, uint8_t out[HORI_REPORT_LEN]) {
    static const uint32_t order[14] = {NP_Y, NP_B, NP_A, NP_X, NP_L, NP_R, NP_ZL, NP_ZR,
                                       NP_MINUS, NP_PLUS, NP_LS, NP_RS, NP_HOME, NP_CAPTURE};
    uint16_t bits = 0;
    for (int i = 0; i < 14; i++) if (s->buttons & order[i]) bits |= (uint16_t)(1u << i);
    out[0] = (uint8_t)bits;
    out[1] = (uint8_t)(bits >> 8);
    out[2] = hat(s->buttons);
    out[3] = s->lx;
    out[4] = (uint8_t)(255 - s->ly);   // DSU 上为大，HID 下为大
    out[5] = s->rx;
    out[6] = (uint8_t)(255 - s->ry);
    out[7] = 0;
}
