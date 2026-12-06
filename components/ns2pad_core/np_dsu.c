#include "np_dsu.h"
#include <string.h>

static uint32_t crc_update(uint32_t c, const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    }
    return c;
}
uint32_t dsu_crc32(const uint8_t *p, size_t n) { return crc_update(0xFFFFFFFFu, p, n) ^ 0xFFFFFFFFu; }

static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static float getf(const uint8_t *p) { uint32_t u = get32(p); float f; memcpy(&f, &u, 4); return f; }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

static void client_header(uint8_t *out, size_t total, uint32_t id, uint32_t type, int slot) {
    memset(out, 0, total);
    memcpy(out, "DSUC", 4);
    put16(out + 4, DSU_PROTOCOL);
    put16(out + 6, (uint32_t)(total - DSU_HEADER));
    put32(out + 12, id);
    put32(out + 16, type);
    out[20] = 1;               // 按槽位
    out[21] = (uint8_t)slot;
}

size_t dsu_build_request(uint8_t out[DSU_REQUEST], int slot, uint32_t id) {
    client_header(out, DSU_REQUEST, id, DSU_MSG_DATA, slot);
    put32(out + 8, dsu_crc32(out, DSU_REQUEST));
    return DSU_REQUEST;
}

size_t dsu_build_rumble(uint8_t out[DSU_RUMBLE], int slot, uint32_t id, const float intensity[2], const float sharpness[2]) {
    client_header(out, DSU_RUMBLE, id, DSU_MSG_RUMBLE, slot);
    for (int m = 0; m < 2; m++) {
        uint32_t u;
        memcpy(&u, &intensity[m], 4); put32(out + 28 + 8 * m, u);
        memcpy(&u, &sharpness[m], 4); put32(out + 32 + 8 * m, u);
    }
    put32(out + 8, dsu_crc32(out, DSU_RUMBLE));
    return DSU_RUMBLE;
}

static int finite3(const float v[3]) {
    for (int i = 0; i < 3; i++) if (!(v[i] == v[i]) || v[i] > 1e6f || v[i] < -1e6f) return 0;
    return 1;
}

int dsu_parse(const uint8_t *p, size_t n, np_state *s, int *slot, uint32_t *number) {
    if (n < DSU_HEADER + 4 + DSU_SAMPLE || memcmp(p, "DSUS", 4) != 0) return 0;
    size_t len = get16(p + 6);
    if (len < 4 + DSU_SAMPLE || DSU_HEADER + len > n || get32(p + 16) != DSU_MSG_DATA) return 0;
    static const uint8_t zero[4];
    uint32_t c = crc_update(0xFFFFFFFFu, p, 8);
    c = crc_update(c, zero, 4);
    c = crc_update(c, p + 12, DSU_HEADER - 12 + len);
    if ((c ^ 0xFFFFFFFFu) != get32(p + 8)) return 0;

    const uint8_t *d = p + DSU_HEADER + 4;
    np_state_neutral(s);
    if (slot) *slot = d[0];
    if (number) *number = get32(d + 12);
    s->connected = d[1] == 2;

    // d[16]: Share L3 R3 Options Up Right Down Left；d[17]: L2 R2 L1 R1 三角 圆 叉 方
    static const uint32_t one[8] = {NP_MINUS, NP_LS, NP_RS, NP_PLUS, NP_UP, NP_RIGHT, NP_DOWN, NP_LEFT};
    static const uint32_t two[8] = {NP_ZL, NP_ZR, NP_L, NP_R, NP_X, NP_A, NP_B, NP_Y};
    uint32_t b = 0;
    for (int i = 0; i < 8; i++) {
        if (d[16] >> i & 1) b |= one[i];
        if (d[17] >> i & 1) b |= two[i];
    }
    if (d[18]) b |= NP_HOME;
    if (d[19]) b |= NP_CAPTURE;
    s->buttons = b;
    s->lx = d[20]; s->ly = d[21]; s->rx = d[22]; s->ry = d[23];
    for (int i = 0; i < 3; i++) { s->acc[i] = getf(d + 56 + 4 * i); s->gyro[i] = getf(d + 68 + 4 * i); }
    if (!finite3(s->acc) || !finite3(s->gyro)) {
        for (int i = 0; i < 3; i++) s->acc[i] = s->gyro[i] = 0;
    }
    // 没传感器的服务端发全 0；加速度计总能感到重力
    s->has_motion = s->acc[0] != 0 || s->acc[1] != 0 || s->acc[2] != 0;
    return 1;
}
