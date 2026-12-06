// USB 设备侧：TinyUSB HID，一个接口、IN/OUT 两个中断端点。
//   HORI：8 ms 推一次 8 字节报告。
//   Pro：主机 OUT 报告交给 np_procon 状态机，先发排队的回复，握手完（0x80 0x04 或 0x03 设 0x30 模式）后 8 ms 推一次 0x30。
#include <string.h>
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "np_hori.h"
#include "np_procon.h"
#include "shared.h"
#include "tinyusb.h"

static const char *TAG = "usb";

enum { EP_OUT = 0x01, EP_IN = 0x81, EP_SIZE = 64, ITF_TOTAL = 1 };
#define CFG_LEN (TUD_CONFIG_DESC_LEN + TUD_HID_INOUT_DESC_LEN)

static pad_mode s_mode;
static procon s_pro;
static SemaphoreHandle_t s_pro_lock;   // tud_hid_set_report_cb（TinyUSB 任务）和 report_task 都碰 s_pro
static TaskHandle_t s_report_task;

// ---- 描述符 ----
static const tusb_desc_device_t hori_device = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE, .bcdUSB = 0x0200,
    .bDeviceClass = 0, .bDeviceSubClass = 0, .bDeviceProtocol = 0, .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = HORI_VID, .idProduct = HORI_PID, .bcdDevice = 0x0572,
    .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 0, .bNumConfigurations = 1,
};
static const tusb_desc_device_t pro_device = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE, .bcdUSB = 0x0200,
    .bDeviceClass = 0, .bDeviceSubClass = 0, .bDeviceProtocol = 0, .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = PROCON_VID, .idProduct = PROCON_PID, .bcdDevice = 0x0210,
    .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 3, .bNumConfigurations = 1,
};

static uint8_t s_cfg[CFG_LEN];

static void build_config(void) {
    const uint8_t hori[] = {
        TUD_CONFIG_DESCRIPTOR(1, ITF_TOTAL, 0, CFG_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 500),
        TUD_HID_INOUT_DESCRIPTOR(0, 0, HID_ITF_PROTOCOL_NONE, HORI_DESC_LEN, EP_OUT, EP_IN, EP_SIZE, 5),
    };
    const uint8_t pro[] = {
        TUD_CONFIG_DESCRIPTOR(1, ITF_TOTAL, 0, CFG_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 500),
        TUD_HID_INOUT_DESCRIPTOR(0, 0, HID_ITF_PROTOCOL_NONE, PROCON_DESC_LEN, EP_OUT, EP_IN, EP_SIZE, 8),
    };
    _Static_assert(sizeof hori == CFG_LEN && sizeof pro == CFG_LEN, "config length");
    memcpy(s_cfg, s_mode == MODE_HORI ? hori : pro, CFG_LEN);
}

static const char *hori_strings[] = {(const char[]){0x09, 0x04}, "HORI CO.,LTD.", "HORIPAD S"};
static const char *pro_strings[] = {(const char[]){0x09, 0x04}, "Nintendo Co., Ltd.", "Pro Controller", "000000000001"};

// ---- TinyUSB 回调 ----
uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance) {
    return s_mode == MODE_HORI ? hori_report_desc : procon_report_desc;
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t type, uint8_t *buf, uint16_t reqlen) {
    np_state s = shared_get_pad();
    if (s_mode == MODE_HORI) {
        if (reqlen < HORI_REPORT_LEN) return 0;
        hori_build_report(&s, buf);
        return HORI_REPORT_LEN;
    }
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t type, uint8_t const *buf, uint16_t len) {
    if (s_mode != MODE_PROCON || !len) return;
    uint8_t tmp[PROCON_REPORT_LEN];
    const uint8_t *p = buf;
    size_t n = len;
    if (report_id != 0) {          // 控制管道 SET_REPORT：TinyUSB 已把 ID 剥掉，补回来
        tmp[0] = report_id;
        n = len + 1 > sizeof tmp ? sizeof tmp : len + 1;
        memcpy(tmp + 1, buf, n - 1);
        p = tmp;
    }
    np_state s = shared_get_pad();
    xSemaphoreTake(s_pro_lock, portMAX_DELAY);
    uint32_t before = s_pro.out_reports;
    procon_handle_out(&s_pro, p, n, &s);
    np_rumble r = s_pro.rumble;
    uint32_t seq = s_pro.rumble_seq;
    xSemaphoreGive(s_pro_lock);
    if (before < 40) ESP_LOGI(TAG, "OUT #%lu: %02x %02x%s", (unsigned long)before + 1, p[0], n > 1 ? p[1] : 0,
                              p[0] == 0x01 && n > 10 ? " (子命令)" : "");
    if (p[0] == 0x01 && n > 10 && before < 40) ESP_LOGI(TAG, "  子命令 0x%02x", p[10]);
    taskENTER_CRITICAL(&g_shared.lock);
    g_shared.rumble = r;
    g_shared.rumble_seq = seq;
    taskEXIT_CRITICAL(&g_shared.lock);
    if (s_report_task) xTaskNotifyGive(s_report_task);   // 回复别等下一个 8 ms
}

void tud_mount_cb(void) {
    ESP_LOGI(TAG, "USB 已被主机枚举");
    g_shared.usb_mounted = 1;
}

void tud_umount_cb(void) {
    ESP_LOGW(TAG, "USB 断开");
    g_shared.usb_mounted = 0;
    g_shared.usb_streaming = 0;
    if (s_mode == MODE_PROCON) {
        xSemaphoreTake(s_pro_lock, portMAX_DELAY);
        uint8_t mac[6]; memcpy(mac, s_pro.mac, 6);
        procon_init(&s_pro, mac, CONFIG_NS2PAD_IMU_ACC_MAP, CONFIG_NS2PAD_IMU_GYRO_MAP);
        xSemaphoreGive(s_pro_lock);
    }
}

// ---- 发报告 ----
static void report_task(void *arg) {
    int64_t last_input = 0;
    uint8_t r[PROCON_REPORT_LEN];
    int streaming_logged = 0;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1));
        if (!tud_mounted() || !tud_hid_ready()) continue;
        int64_t now = esp_timer_get_time();

        if (s_mode == MODE_HORI) {
            g_shared.usb_streaming = 1;
            if (now - last_input >= 8000) {
                np_state s = shared_get_pad();
                hori_build_report(&s, r);
                if (tud_hid_report(0, r, HORI_REPORT_LEN)) last_input = now;
            }
            continue;
        }

        xSemaphoreTake(s_pro_lock, portMAX_DELAY);
        int have = procon_pop_reply(&s_pro, r);
        int stream = procon_streaming(&s_pro);
        if (!have && stream && now - last_input >= 8000) {
            np_state s = shared_get_pad();
            procon_build_input(&s_pro, &s, r);
            have = 2;
        }
        xSemaphoreGive(s_pro_lock);
        g_shared.usb_streaming = stream;
        if (stream && !streaming_logged) { ESP_LOGI(TAG, "Pro 握手完成，开始推 0x30 ✅"); streaming_logged = 1; }
        if (!stream) streaming_logged = 0;
        if (!have) continue;
        if (!tud_hid_report(0, r, PROCON_REPORT_LEN)) ESP_LOGW(TAG, "发送 0x%02x 失败", r[0]);
        else if (have == 2) last_input = now;
    }
}

void usb_pad_start(pad_mode mode) {
    s_mode = mode;
    s_pro_lock = xSemaphoreCreateMutex();
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    procon_init(&s_pro, mac, CONFIG_NS2PAD_IMU_ACC_MAP, CONFIG_NS2PAD_IMU_GYRO_MAP);
    build_config();
    tinyusb_config_t cfg = {
        .device_descriptor = mode == MODE_HORI ? &hori_device : &pro_device,
        .string_descriptor = mode == MODE_HORI ? hori_strings : pro_strings,
        .string_descriptor_count = mode == MODE_HORI ? 3 : 4,
        .external_phy = false,
        .configuration_descriptor = s_cfg,
    };
    ESP_ERROR_CHECK(tinyusb_driver_install(&cfg));
    xTaskCreatePinnedToCore(report_task, "usb_report", 4096, NULL, 6, &s_report_task, 1);
}
