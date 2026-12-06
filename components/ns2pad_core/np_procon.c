#include "np_procon.h"
#include <math.h>
#include <string.h>

// Pro 手柄 USB 报告描述符（按真机描述符的结构写：0x30 输入带按键/摇杆/方向帽声明，
// 0x21/0x81 输入和 0x01/0x10/0x80/0x82 输出都是 63 字节厂商数据）
const uint8_t procon_report_desc[] = {
    0x05, 0x01, 0x15, 0x00, 0x09, 0x04, 0xA1, 0x01,
    0x85, 0x30,                                     // Report ID 0x30
    0x05, 0x01, 0x05, 0x09, 0x19, 0x01, 0x29, 0x0A, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x0A,
    0x55, 0x00, 0x65, 0x00, 0x81, 0x02,
    0x05, 0x09, 0x19, 0x0B, 0x29, 0x0E, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x04, 0x81, 0x02,
    0x75, 0x01, 0x95, 0x02, 0x81, 0x03,
    0x0B, 0x01, 0x00, 0x01, 0x00, 0xA1, 0x00,
    0x0B, 0x30, 0x00, 0x01, 0x00, 0x0B, 0x31, 0x00, 0x01, 0x00, 0x0B, 0x32, 0x00, 0x01, 0x00, 0x0B, 0x35, 0x00, 0x01, 0x00,
    0x15, 0x00, 0x27, 0xFF, 0xFF, 0x00, 0x00, 0x75, 0x10, 0x95, 0x04, 0x81, 0x02,
    0xC0,
    0x0B, 0x39, 0x00, 0x01, 0x00, 0x15, 0x00, 0x25, 0x07, 0x35, 0x00, 0x46, 0x3B, 0x01, 0x65, 0x14,
    0x75, 0x04, 0x95, 0x01, 0x81, 0x02,
    0x05, 0x09, 0x19, 0x0F, 0x29, 0x12, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x04, 0x81, 0x02,
    0x75, 0x08, 0x95, 0x34, 0x81, 0x03,
    0x06, 0x00, 0xFF,
    0x85, 0x21, 0x09, 0x01, 0x75, 0x08, 0x95, 0x3F, 0x81, 0x03,
    0x85, 0x81, 0x09, 0x02, 0x75, 0x08, 0x95, 0x3F, 0x81, 0x03,
    0x85, 0x01, 0x09, 0x03, 0x75, 0x08, 0x95, 0x3F, 0x91, 0x83,
    0x85, 0x10, 0x09, 0x04, 0x75, 0x08, 0x95, 0x3F, 0x91, 0x83,
    0x85, 0x80, 0x09, 0x05, 0x75, 0x08, 0x95, 0x3F, 0x91, 0x83,
    0x85, 0x82, 0x09, 0x06, 0x75, 0x08, 0x95, 0x3F, 0x91, 0x83,
    0xC0,
};
const size_t procon_report_desc_len = sizeof procon_report_desc;

// ---- 轴置换 ----
int np_axis_map_parse(np_axis_map *m, const char *spec) {
    np_axis_map r;
    const char *s = spec ? spec : "";
    for (int i = 0; i < 3; i++) {
        while (*s == ' ') s++;
        int8_t sign = 1;
        if (*s == '-') { sign = -1; s++; } else if (*s == '+') s++;
        if (*s < 'x' || *s > 'z') goto bad;
        r.axis[i] = (int8_t)(*s - 'x'); r.sign[i] = sign; s++;
        while (*s == ' ') s++;
        if (i < 2) { if (*s != ',') goto bad; s++; }
    }
    if (*s) goto bad;
    if (r.axis[0] == r.axis[1] || r.axis[0] == r.axis[2] || r.axis[1] == r.axis[2]) goto bad;
    *m = r;
    return 1;
bad:
    for (int i = 0; i < 3; i++) { m->axis[i] = (int8_t)i; m->sign[i] = 1; }
    return 0;
}
void np_axis_map_apply(const np_axis_map *m, const float in[3], float out[3]) {
    for (int i = 0; i < 3; i++) out[i] = m->sign[i] * in[m->axis[i]];
}

// ---- 摇杆 ----
enum { STICK_CENTER = 0x800, STICK_SPAN = 0x600 };
uint16_t procon_stick_axis(uint8_t v) {
    int d = v >= 128 ? (v - 128) * STICK_SPAN / 127 : (v - 128) * STICK_SPAN / 128;
    return (uint16_t)(STICK_CENTER + d);
}
void procon_pack_stick(uint8_t out[3], uint16_t x, uint16_t y) {
    out[0] = (uint8_t)(x & 0xFF);
    out[1] = (uint8_t)(((x >> 8) & 0x0F) | ((y & 0x0F) << 4));
    out[2] = (uint8_t)(y >> 4);
}

// ---- 虚拟 SPI flash：主机会读的几块，其余 0xFF（= 无用户校准）----
typedef struct { uint32_t addr; uint8_t len; const uint8_t *data; } spi_region;
static const uint8_t spi_6012[] = {0x03};                  // 设备类型：Pro
static const uint8_t spi_601b[] = {0x01};                  // 颜色有效
static const uint8_t spi_6020[] = {                        // IMU 出厂校准：加速度原点/系数、陀螺原点/系数
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x40, 0x00, 0x40,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3B, 0x34, 0x3B, 0x34, 0x3B, 0x34};
// 摇杆出厂校准：左 = 上偏、中心、下偏；右 = 中心、下偏、上偏；每对 12 位 x,y 打包
// 0x600,0x600 → 00 06 60；0x800,0x800 → 00 08 80
static const uint8_t spi_603d[] = {
    0x00, 0x06, 0x60, 0x00, 0x08, 0x80, 0x00, 0x06, 0x60,
    0x00, 0x08, 0x80, 0x00, 0x06, 0x60, 0x00, 0x06, 0x60};
static const uint8_t spi_6050[] = {                        // 机身、按键、左握把、右握把颜色
    0x32, 0x32, 0x32, 0xFF, 0xFF, 0xFF, 0x32, 0x32, 0x32, 0x32, 0x32, 0x32};
static const uint8_t spi_6080[] = {                        // 六轴水平偏移 + 左摇杆参数（死区/量程）
    0x50, 0xFD, 0x00, 0x00, 0xC6, 0x0F,
    0x0F, 0x30, 0x61, 0x96, 0x30, 0xF3, 0xD4, 0x14, 0x54, 0x41, 0x15, 0x54, 0xC7, 0x79, 0x9C, 0x33, 0x36, 0x63};
static const uint8_t spi_6098[] = {                        // 右摇杆参数
    0x0F, 0x30, 0x61, 0x96, 0x30, 0xF3, 0xD4, 0x14, 0x54, 0x41, 0x15, 0x54, 0xC7, 0x79, 0x9C, 0x33, 0x36, 0x63};
static const spi_region spi_regions[] = {
    {0x6012, sizeof spi_6012, spi_6012}, {0x601B, sizeof spi_601b, spi_601b},
    {0x6020, sizeof spi_6020, spi_6020}, {0x603D, sizeof spi_603d, spi_603d},
    {0x6050, sizeof spi_6050, spi_6050}, {0x6080, sizeof spi_6080, spi_6080},
    {0x6098, sizeof spi_6098, spi_6098},
};

size_t procon_spi_read(uint32_t addr, uint8_t len, uint8_t *out) {
    memset(out, 0xFF, len);
    for (size_t r = 0; r < sizeof spi_regions / sizeof spi_regions[0]; r++) {
        const spi_region *g = &spi_regions[r];
        for (uint32_t i = 0; i < len; i++) {
            uint32_t a = addr + i;
            if (a >= g->addr && a < g->addr + g->len) out[i] = g->data[a - g->addr];
        }
    }
    return len;
}

// ---- HD 震动解码 ----
// 每个马达 4 字节：高频频率（字节 0 + 字节 1 bit0）、高频振幅（字节 1 bit1..7）、低频频率（字节 2 bit0..6）、低频振幅（字节 2 bit7 + 字节 3）。
// 振幅码 0..100 对应近似对数刻度（0 → 0，100 → 1.0）；频率码 f = 10 * 2^(code/32) Hz。中性值 00 01 40 40 = 静止。
static float amp_from_index(int idx) {
    if (idx <= 0) return 0;
    if (idx > 100) idx = 100;
    return exp2f((float)(idx - 100) / 14.9f);
}
void procon_rumble_decode(const uint8_t d[4], float *intensity, float *sharpness) {
    int hf_idx = (d[1] & 0xFE) >> 1;
    int lf_idx = (d[3] & 0x7F) >= 0x40 ? ((d[3] & 0x7F) - 0x40) * 2 + (d[2] >> 7) : 0;
    float hf_a = amp_from_index(hf_idx), lf_a = amp_from_index(lf_idx);
    int hf_code = (((d[1] & 1) << 8 | d[0]) >> 2) + 0x60;
    int lf_code = (d[2] & 0x7F) + 0x40;
    float hf_f = 10.f * exp2f(hf_code / 32.f), lf_f = 10.f * exp2f(lf_code / 32.f);
    float i = sqrtf(hf_a * hf_a + lf_a * lf_a);
    *intensity = i > 1 ? 1 : i;
    if (hf_a + lf_a <= 0) { *sharpness = 0; return; }
    float f = (hf_a * hf_f + lf_a * lf_f) / (hf_a + lf_a);
    float s = log2f(f / 40.f) / log2f(1250.f / 40.f);   // 40 Hz → 0，1250 Hz → 1
    *sharpness = s < 0 ? 0 : s > 1 ? 1 : s;
}

static void take_rumble(procon *p, const uint8_t *buf, size_t len) {
    if (len < 10) return;
    procon_rumble_decode(buf + 2, &p->rumble.intensity[0], &p->rumble.sharpness[0]);
    procon_rumble_decode(buf + 6, &p->rumble.intensity[1], &p->rumble.sharpness[1]);
    p->rumble_seq++;
}

// ---- 报告拼装 ----
void procon_init(procon *p, const uint8_t mac[6], const char *acc_map, const char *gyro_map) {
    memset(p, 0, sizeof *p);
    memcpy(p->mac, mac, 6);
    p->battery = 0x91;      // 满电、充电中、USB 供电
    np_axis_map_parse(&p->acc_map, acc_map);
    np_axis_map_parse(&p->gyro_map, gyro_map);
}

static uint8_t *enqueue(procon *p) {
    if (p->q_count == PROCON_QUEUE) {          // 满了丢最旧的
        p->q_head = (p->q_head + 1) % PROCON_QUEUE;
        p->q_count--;
    }
    uint8_t *r = p->queue[(p->q_head + p->q_count) % PROCON_QUEUE];
    p->q_count++;
    memset(r, 0, PROCON_REPORT_LEN);
    return r;
}

int procon_pop_reply(procon *p, uint8_t out[PROCON_REPORT_LEN]) {
    if (!p->q_count) return 0;
    memcpy(out, p->queue[p->q_head], PROCON_REPORT_LEN);
    p->q_head = (p->q_head + 1) % PROCON_QUEUE;
    p->q_count--;
    return 1;
}

int procon_streaming(const procon *p) { return p->hid_only || p->input_mode == 0x30; }

// 0x30 / 0x21 共有的前 13 字节：ID、计时、电量、按键 3 字节、左右摇杆各 3 字节、震动状态
static void fill_common(procon *p, const np_state *st, uint8_t *r, uint8_t id) {
    r[0] = id;
    r[1] = p->timer++;
    r[2] = p->battery;
    uint32_t b = st->buttons;
    r[3] = (uint8_t)b; r[4] = (uint8_t)(b >> 8); r[5] = (uint8_t)(b >> 16);
    procon_pack_stick(r + 6, procon_stick_axis(st->lx), procon_stick_axis(st->ly));
    procon_pack_stick(r + 9, procon_stick_axis(st->rx), procon_stick_axis(st->ry));
    r[12] = 0x80;
}

static int16_t clamp16(float v) {
    if (v > 32767.f) return 32767;
    if (v < -32768.f) return -32768;
    return (int16_t)lrintf(v);
}

void procon_build_input(procon *p, const np_state *st, uint8_t out[PROCON_REPORT_LEN]) {
    memset(out, 0, PROCON_REPORT_LEN);
    fill_common(p, st, out, 0x30);
    if (!st->has_motion) return;
    // 有了 SPI 0x6020 的校准：加速度 4096 计数 = 1 G；陀螺 13371 计数 = 936 度/秒
    float acc[3], gyro[3];
    np_axis_map_apply(&p->acc_map, st->acc, acc);
    np_axis_map_apply(&p->gyro_map, st->gyro, gyro);
    int16_t v[6];
    for (int i = 0; i < 3; i++) { v[i] = clamp16(acc[i] * 4096.f); v[3 + i] = clamp16(gyro[i] * (13371.f / 936.f)); }
    for (int f = 0; f < 3; f++)                       // 3 帧同一个样本（DSU 一包只有一帧）
        for (int i = 0; i < 6; i++) {
            out[13 + 12 * f + 2 * i] = (uint8_t)v[i];
            out[14 + 12 * f + 2 * i] = (uint8_t)((uint16_t)v[i] >> 8);
        }
}

static void subcommand(procon *p, const uint8_t *buf, size_t len, const np_state *st) {
    uint8_t cmd = len > 10 ? buf[10] : 0;
    const uint8_t *arg = buf + 11;
    size_t nargs = len > 11 ? len - 11 : 0;
    uint8_t *r = enqueue(p);
    fill_common(p, st, r, 0x21);
    uint8_t *d = r + 15;
    r[13] = 0x80;                 // 默认：ACK，无数据
    r[14] = cmd;
    switch (cmd) {
    case 0x01:                    // 蓝牙手动配对：有线下照样回一句
        r[13] = 0x81; d[0] = 0x03;
        break;
    case 0x02:                    // 设备信息
        r[13] = 0x82;
        d[0] = 0x04; d[1] = 0x33;             // 固件版本
        d[2] = 0x03; d[3] = 0x02;             // Pro 手柄
        memcpy(d + 4, p->mac, 6);
        d[10] = 0x01; d[11] = 0x01;           // 用 SPI 里的颜色
        break;
    case 0x03:                    // 设置输入报告模式
        if (nargs >= 1) p->input_mode = arg[0];
        break;
    case 0x04:                    // 扳机按下时长
        r[13] = 0x83;
        break;
    case 0x10: {                  // SPI 读
        if (nargs < 5) break;
        uint32_t addr = (uint32_t)arg[0] | (uint32_t)arg[1] << 8 | (uint32_t)arg[2] << 16 | (uint32_t)arg[3] << 24;
        uint8_t n = arg[4] > 0x1D ? 0x1D : arg[4];
        r[13] = 0x90;
        memcpy(d, arg, 4); d[4] = n;
        procon_spi_read(addr, n, d + 5);
        break;
    }
    case 0x21: {                  // NFC/IR MCU 配置
        static const uint8_t mcu[] = {0x01, 0x00, 0xFF, 0x00, 0x08, 0x00, 0x1B, 0x01};
        r[13] = 0xA0;
        memcpy(d, mcu, sizeof mcu);
        r[49] = 0xC8;             // 这条回复末尾的 CRC-8
        break;
    }
    case 0x30:                    // 玩家灯
        if (nargs >= 1) p->player_lights = arg[0];
        break;
    case 0x31:
        r[13] = 0xB0; d[0] = p->player_lights;
        break;
    case 0x40:
        if (nargs >= 1) p->imu_enabled = arg[0] != 0;
        break;
    case 0x43:                    // 读 IMU 寄存器：回全 0
        r[13] = 0xC0;
        if (nargs >= 2) { d[0] = arg[0]; d[1] = arg[1]; }
        break;
    case 0x50:                    // 电池电压
        r[13] = 0xD0; d[0] = 0x83; d[1] = 0x06;
        break;
    default:                      // 0x08 0x22 0x38 0x41 0x48 0x06 等：只 ACK
        break;
    }
}

void procon_handle_out(procon *p, const uint8_t *buf, size_t len, const np_state *st) {
    if (len < 1) return;
    p->out_reports++;
    p->last_cmd[0] = buf[0];
    p->last_cmd[1] = len > 1 ? buf[1] : 0;
    switch (buf[0]) {
    case 0x80: {
        if (len < 2) return;
        uint8_t *r;
        switch (buf[1]) {
        case 0x01:
            r = enqueue(p);
            r[0] = 0x81; r[1] = 0x01; r[2] = 0x00; r[3] = 0x03;
            for (int i = 0; i < 6; i++) r[4 + i] = p->mac[5 - i];
            break;
        case 0x02: case 0x03:
            r = enqueue(p);
            r[0] = 0x81; r[1] = buf[1];
            break;
        case 0x04: p->hid_only = 1; break;
        case 0x05: p->hid_only = 0; break;
        default: break;
        }
        break;
    }
    case 0x01:
        take_rumble(p, buf, len);
        subcommand(p, buf, len, st);
        break;
    case 0x10:
        take_rumble(p, buf, len);
        break;
    default:
        break;
    }
}
