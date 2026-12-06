// ESP32-S3 → NS2 有线手柄：Wi-Fi 收 pad2dsu 的 DSU 包，原生 USB 当 HORI 手柄或有线 Pro 手柄。
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "shared.h"

static const char *TAG = "ns2pad";

shared_t g_shared = {.lock = portMUX_INITIALIZER_UNLOCKED};
pad_mode g_mode;

static pad_mode load_mode(void) {
    pad_mode m = 
#if CONFIG_NS2PAD_DEFAULT_PROCON
        MODE_PROCON;
#else
        MODE_HORI;
#endif
    nvs_handle_t h;
    if (nvs_open("ns2pad", NVS_READONLY, &h) == ESP_OK) {
        uint8_t v;
        if (nvs_get_u8(h, "mode", &v) == ESP_OK && v <= MODE_PROCON) m = (pad_mode)v;
        nvs_close(h);
    }
    return m;
}

static void save_mode(pad_mode m) {
    nvs_handle_t h;
    if (nvs_open("ns2pad", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "mode", (uint8_t)m);
        nvs_commit(h);
        nvs_close(h);
    }
}

void ns2pad_set_mode_and_reboot(pad_mode m) {
    save_mode(m);
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
}

// 上电后 3 秒内（灯白色时）按一下 BOOT：切到另一种模式，记进 NVS，重启（USB 要重新枚举）。
// 不能按住上电：GPIO0 是启动脚，复位瞬间为低会进 ROM 下载模式
static void mode_button_task(void *arg) {
    const gpio_num_t pin = CONFIG_NS2PAD_MODE_BUTTON_GPIO;
    gpio_config_t io = {.pin_bit_mask = 1ULL << pin, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_config(&io);
    vTaskDelay(pdMS_TO_TICKS(50));
    g_shared.mode_window = 1;
    int64_t end = esp_timer_get_time() + 3000000;
    while (esp_timer_get_time() < end) {
        if (gpio_get_level(pin) == 0) {
            pad_mode next = g_mode == MODE_HORI ? MODE_PROCON : MODE_HORI;
            ESP_LOGW(TAG, "BOOT 键：切到 %s 模式并重启", next == MODE_HORI ? "HORI" : "Pro");
            ns2pad_set_mode_and_reboot(next);
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    g_shared.mode_window = 0;
    vTaskDelete(NULL);
}

void app_main(void) {
    netlog_install();
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    np_state_neutral(&g_shared.pad);
    g_mode = load_mode();
    ESP_LOGI(TAG, "模式：%s（上电 3 秒内、灯白色时按一下 BOOT 切换）", g_mode == MODE_HORI ? "HORI 0F0D:0092" : "Pro 手柄 057E:2009");

    status_led_start();
    usb_pad_start(g_mode);
    xTaskCreate(mode_button_task, "mode_btn", 3072, NULL, 3, NULL);
    net_dsu_start();
    netctl_start();

    // 每 5 秒一行状态：UART 口能看，Wi-Fi 上 ./flash.sh --log 也能看
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        taskENTER_CRITICAL(&g_shared.lock);
        shared_t s = g_shared;
        taskEXIT_CRITICAL(&g_shared.lock);
        int64_t age = s.pad_us ? (esp_timer_get_time() - s.pad_us) / 1000 : -1;
        ESP_LOGI(TAG, "wifi=%d usb_mounted=%d streaming=%d dsu_packets=%lu last=%lldms buttons=%06lx L=(%u,%u) R=(%u,%u) rumble_seq=%lu",
                 s.wifi_up, s.usb_mounted, s.usb_streaming, (unsigned long)s.dsu_packets, age, (unsigned long)s.pad.buttons,
                 s.pad.lx, s.pad.ly, s.pad.rx, s.pad.ry, (unsigned long)s.rumble_seq);
    }
}
