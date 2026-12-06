// host 单元测试：DSU 解析/拼包、HORI 报告、Pro 手柄握手/子命令/输入报告/震动解码。
// 跑法：make -C test
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "np_dsu.h"
#include "np_hori.h"
#include "np_procon.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define NEAR(a, b, e) CHECK(fabsf((float)(a) - (float)(b)) <= (e))

static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }
static void putf(uint8_t *p, float f) { uint32_t u; memcpy(&u, &f, 4); put32(p, u); }

// 按 pad2dsu.swift 的 dataPayload/frame 布局造一个服务端包
static size_t server_packet(uint8_t *out, uint8_t b1, uint8_t b2, uint8_t ps, const uint8_t sticks[4], const float acc[3], const float gyro[3]) {
    size_t n = DSU_HEADER + 4 + DSU_SAMPLE;
    memset(out, 0, n);
    memcpy(out, "DSUS", 4);
    out[4] = 1001 & 0xFF; out[5] = 1001 >> 8;
    out[6] = (uint8_t)(n - DSU_HEADER); out[7] = 0;
    put32(out + 12, 0x12345678);
    put32(out + 16, DSU_MSG_DATA);
    uint8_t *d = out + 20;
    d[0] = 0; d[1] = 2; d[2] = 2; d[3] = 1;
    put32(d + 12, 77);
    d[16] = b1; d[17] = b2; d[18] = ps;
    memcpy(d + 20, sticks, 4);
    for (int i = 0; i < 3; i++) { putf(d + 56 + 4 * i, acc[i]); putf(d + 68 + 4 * i, gyro[i]); }
    put32(out + 8, dsu_crc32(out, n));
    return n;
}

static void test_dsu(void) {
    CHECK(dsu_crc32((const uint8_t *)"123456789", 9) == 0xCBF43926u);

    uint8_t req[DSU_REQUEST];
    CHECK(dsu_build_request(req, 0, 0xAABBCCDD) == 28);
    CHECK(memcmp(req, "DSUC", 4) == 0);
    CHECK(req[4] == 0xE9 && req[5] == 0x03);            // 1001
    CHECK(req[6] == 12 && req[7] == 0);
    CHECK(req[16] == 0x02 && req[17] == 0x00 && req[18] == 0x10 && req[19] == 0x00);
    CHECK(req[20] == 1 && req[21] == 0);
    uint32_t crc = req[8] | req[9] << 8 | req[10] << 16 | (uint32_t)req[11] << 24;
    uint8_t z[DSU_REQUEST]; memcpy(z, req, sizeof z); memset(z + 8, 0, 4);
    CHECK(crc == dsu_crc32(z, sizeof z));

    float in[2] = {0.5f, 0.25f}, sh[2] = {0.1f, 0.9f};
    uint8_t rb[DSU_RUMBLE];
    CHECK(dsu_build_rumble(rb, 0, 1, in, sh) == 44);
    CHECK(rb[16] == 0x03 && rb[18] == 0x10);
    float f; memcpy(&f, rb + 28, 4); NEAR(f, 0.5f, 0);     // pad2dsu 读 f(28) f(32) f(36) f(40)
    memcpy(&f, rb + 32, 4); NEAR(f, 0.1f, 0);
    memcpy(&f, rb + 36, 4); NEAR(f, 0.25f, 0);
    memcpy(&f, rb + 40, 4); NEAR(f, 0.9f, 0);

    uint8_t pk[128];
    const uint8_t sticks[4] = {255, 0, 128, 200};
    const float acc[3] = {0.f, 0.f, -1.f}, gyro[3] = {10.f, -20.f, 30.f};
    // 叉(0x40) → B、圆(0x20) → A；Share(0x01) → Minus、Up(0x10)
    size_t n = server_packet(pk, 0x11, 0x60, 1, sticks, acc, gyro);
    np_state s; int slot = -1; uint32_t num = 0;
    CHECK(dsu_parse(pk, n, &s, &slot, &num) == 1);
    CHECK(slot == 0 && num == 77 && s.connected);
    CHECK(s.buttons == (NP_MINUS | NP_UP | NP_A | NP_B | NP_HOME));
    CHECK(s.lx == 255 && s.ly == 0 && s.rx == 128 && s.ry == 200);
    NEAR(s.acc[2], -1.f, 0); NEAR(s.gyro[1], -20.f, 0);
    CHECK(s.has_motion);

    // 三角 → X、方 → Y、L1/R1/L2/R2
    n = server_packet(pk, 0, 0x9F, 0, sticks, (float[3]){0}, (float[3]){0});
    CHECK(dsu_parse(pk, n, &s, NULL, NULL) == 1);
    CHECK(s.buttons == (NP_X | NP_Y | NP_L | NP_R | NP_ZL | NP_ZR));
    CHECK(!s.has_motion);

    pk[30] ^= 1;                                    // 坏 CRC
    CHECK(dsu_parse(pk, n, &s, NULL, NULL) == 0);
    CHECK(dsu_parse(req, sizeof req, &s, NULL, NULL) == 0);   // 客户端包
    CHECK(dsu_parse(pk, 50, &s, NULL, NULL) == 0);            // 截断

    CHECK(np_home_combo(NP_MINUS | NP_PLUS | NP_A) == (NP_HOME | NP_A));
    CHECK(np_home_combo(NP_MINUS | NP_A) == (NP_MINUS | NP_A));
}

static void test_hori(void) {
    np_state s; np_state_neutral(&s);
    uint8_t r[8];
    hori_build_report(&s, r);
    CHECK(r[0] == 0 && r[1] == 0 && r[2] == 8 && r[3] == 128 && r[4] == 127 && r[5] == 128 && r[6] == 127);
    s.buttons = NP_A | NP_Y | NP_HOME | NP_CAPTURE | NP_UP | NP_RIGHT;
    s.ly = 255;                                      // 推满上
    hori_build_report(&s, r);
    CHECK(r[0] == (0x01 | 0x04) && r[1] == (0x10 | 0x20));
    CHECK(r[2] == 1);
    CHECK(r[4] == 0);
    s.buttons = NP_DOWN | NP_LEFT; hori_build_report(&s, r); CHECK(r[2] == 5);
    s.buttons = NP_LEFT; hori_build_report(&s, r); CHECK(r[2] == 6);
    CHECK(hori_report_desc_len == HORI_DESC_LEN && HORI_DESC_LEN == 86);           // 真 HORIPAD 描述符就是 86 字节
    CHECK(procon_report_desc_len == PROCON_DESC_LEN && PROCON_DESC_LEN == 203);        // 真 Pro 手柄 203 字节
}

static void test_procon(void) {
    const uint8_t mac[6] = {0x98, 0xB6, 0xE9, 0x11, 0x22, 0x33};
    procon p; procon_init(&p, mac, "-y,x,-z", "y,-x,-z");
    np_state s; np_state_neutral(&s);
    uint8_t out[64], r[64];

    // 摇杆
    CHECK(procon_stick_axis(128) == 0x800);
    CHECK(procon_stick_axis(255) == 0x800 + 0x600);
    CHECK(procon_stick_axis(0) == 0x800 - 0x600);
    uint8_t st[3]; procon_pack_stick(st, 0x123, 0xABC);
    CHECK(st[0] == 0x23 && st[1] == 0xC1 && st[2] == 0xAB);

    // 0x80 0x01 → 81 01 00 03 + MAC 反序
    memset(out, 0, sizeof out); out[0] = 0x80; out[1] = 0x01;
    procon_handle_out(&p, out, 64, &s);
    CHECK(procon_pop_reply(&p, r));
    CHECK(r[0] == 0x81 && r[1] == 0x01 && r[2] == 0 && r[3] == 3);
    CHECK(r[4] == 0x33 && r[9] == 0x98);
    CHECK(!procon_pop_reply(&p, r));

    out[1] = 0x02; procon_handle_out(&p, out, 64, &s);
    CHECK(procon_pop_reply(&p, r) && r[0] == 0x81 && r[1] == 0x02);
    out[1] = 0x03; procon_handle_out(&p, out, 64, &s);
    CHECK(procon_pop_reply(&p, r) && r[0] == 0x81 && r[1] == 0x03);
    CHECK(!procon_streaming(&p));
    out[1] = 0x04; procon_handle_out(&p, out, 64, &s);
    CHECK(!procon_pop_reply(&p, r));
    CHECK(procon_streaming(&p));

    // 子命令 0x02 设备信息
    s.buttons = NP_A | NP_ZL;
    memset(out, 0, sizeof out);
    out[0] = 0x01; out[1] = 0x00;
    const uint8_t neutral[8] = {0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40};
    memcpy(out + 2, neutral, 8);
    out[10] = 0x02;
    procon_handle_out(&p, out, 64, &s);
    CHECK(procon_pop_reply(&p, r));
    CHECK(r[0] == 0x21 && r[2] == 0x91);
    CHECK(r[3] == 0x08 && r[4] == 0x00 && r[5] == 0x80);
    CHECK(r[6] == 0x00 && r[7] == 0x08 && r[8] == 0x80);      // 中心 0x800,0x800
    CHECK(r[13] == 0x82 && r[14] == 0x02);
    CHECK(r[17] == 0x03 && memcmp(r + 19, mac, 6) == 0);
    NEAR(p.rumble.intensity[0], 0, 0); NEAR(p.rumble.intensity[1], 0, 0);

    // SPI 读 0x603D 18 字节
    out[10] = 0x10; out[11] = 0x3D; out[12] = 0x60; out[13] = 0; out[14] = 0; out[15] = 18;
    procon_handle_out(&p, out, 64, &s);
    CHECK(procon_pop_reply(&p, r));
    CHECK(r[13] == 0x90 && r[14] == 0x10);
    CHECK(r[15] == 0x3D && r[16] == 0x60 && r[19] == 18);
    CHECK(r[20] == 0x00 && r[21] == 0x06 && r[22] == 0x60 && r[23] == 0x00 && r[24] == 0x08 && r[25] == 0x80);
    // 用户校准区没写 → 0xFF
    uint8_t spi[4]; procon_spi_read(0x8010, 4, spi);
    CHECK(spi[0] == 0xFF && spi[3] == 0xFF);
    procon_spi_read(0x6026, 2, spi);
    CHECK(spi[0] == 0x00 && spi[1] == 0x40);
    // 读太长被截到 0x1D
    out[15] = 0x40; procon_handle_out(&p, out, 64, &s);
    CHECK(procon_pop_reply(&p, r) && r[19] == 0x1D);

    // 0x03 设模式、0x40 开 IMU、0x21 MCU 配置
    out[10] = 0x03; out[11] = 0x30; procon_handle_out(&p, out, 64, &s);
    CHECK(procon_pop_reply(&p, r) && r[13] == 0x80 && r[14] == 0x03 && p.input_mode == 0x30);
    out[10] = 0x40; out[11] = 0x01; procon_handle_out(&p, out, 64, &s);
    CHECK(procon_pop_reply(&p, r) && p.imu_enabled);
    out[10] = 0x21; out[11] = 0x21; procon_handle_out(&p, out, 64, &s);
    CHECK(procon_pop_reply(&p, r) && r[13] == 0xA0 && r[15] == 0x01 && r[49] == 0xC8);
    out[10] = 0x04; procon_handle_out(&p, out, 64, &s);
    CHECK(procon_pop_reply(&p, r) && r[13] == 0x83);

    // 队列：塞满 10 条只留最近 8 条
    out[10] = 0x48;
    for (int i = 0; i < 10; i++) procon_handle_out(&p, out, 64, &s);
    int k = 0; while (procon_pop_reply(&p, r)) k++;
    CHECK(k == PROCON_QUEUE);

    // 计时字节递增
    procon_build_input(&p, &s, r); uint8_t t0 = r[1];
    procon_build_input(&p, &s, r); CHECK((uint8_t)(r[1] - t0) == 1);

    // 0x30 + IMU：平放 DSU acc (0,0,-1) → Pro 原始 z = +4096；DSU 陀螺 x=+100 度/秒 → 原始 y = -100*13371/936
    s.has_motion = 1;
    s.acc[0] = 0; s.acc[1] = 0; s.acc[2] = -1;
    s.gyro[0] = 100; s.gyro[1] = 0; s.gyro[2] = 0;
    procon_build_input(&p, &s, r);
    CHECK(r[0] == 0x30);
    int16_t az = (int16_t)(r[17] | r[18] << 8), gy = (int16_t)(r[21] | r[22] << 8);
    CHECK(az == 4096);
    NEAR(gy, -100.f * 13371.f / 936.f, 1);
    CHECK(memcmp(r + 13, r + 25, 12) == 0 && memcmp(r + 13, r + 37, 12) == 0);

    // 0x10 震动：左马达低频满振幅
    memset(out, 0, sizeof out);
    out[0] = 0x10;
    const uint8_t loud[8] = {0x00, 0x01, 0x40 | 0x80, 0x72, 0x00, 0x01, 0x40, 0x40};
    memcpy(out + 2, loud, 8);
    uint32_t seq = p.rumble_seq;
    procon_handle_out(&p, out, 64, &s);
    CHECK(p.rumble_seq == seq + 1);
    CHECK(!procon_pop_reply(&p, r));
    CHECK(p.rumble.intensity[0] > 0.9f);
    NEAR(p.rumble.intensity[1], 0, 0);
    CHECK(p.rumble.sharpness[0] > 0.2f && p.rumble.sharpness[0] < 0.6f);   // 160 Hz
    float a, b;
    const uint8_t hf[4] = {0x00, 0x01 | 0xC8, 0x40, 0x40};                 // 高频 320 Hz 满振幅
    procon_rumble_decode(hf, &a, &b);
    CHECK(a > 0.99f && b > 0.5f && b < 0.7f);
    const uint8_t weak[4] = {0x00, 0x01 | 0x02, 0x40, 0x40};
    procon_rumble_decode(weak, &a, &b);
    CHECK(a > 0.005f && a < 0.02f);

    // 0x80 0x05 停推
    out[0] = 0x80; out[1] = 0x05; procon_handle_out(&p, out, 64, &s);
    CHECK(!p.hid_only);
}

static void test_axis_map(void) {
    np_axis_map m;
    CHECK(np_axis_map_parse(&m, "-y, x ,-z"));
    float o[3]; np_axis_map_apply(&m, (float[3]){1, 2, 3}, o);
    CHECK(o[0] == -2 && o[1] == 1 && o[2] == -3);
    CHECK(!np_axis_map_parse(&m, "x,x,z"));
    CHECK(m.axis[0] == 0 && m.sign[0] == 1);
    CHECK(!np_axis_map_parse(&m, "x,y"));
    CHECK(!np_axis_map_parse(&m, "x,y,z,"));
    CHECK(np_axis_map_parse(&m, "+z,y,x"));
}

int main(void) {
    test_dsu();
    test_hori();
    test_procon();
    test_axis_map();
    printf("%d/%d checks passed\n", checks - fails, checks);
    return fails != 0;
}
