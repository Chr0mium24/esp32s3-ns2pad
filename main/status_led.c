// 板载 RGB 灯显示状态：
//   颜色 = 模式（蓝 = HORI，绿 = Pro）
//   慢闪 = Wi-Fi 没连上；快闪 = Wi-Fi 好了但没收到 DSU 包；常亮 = 在收 DSU 包
//   开机头 3 秒白色 = 可以按 BOOT 切模式
//   亮度高 = USB 已在出报告（HORI 挂载 / Pro 握手完成），亮度低 = 还没有
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"
#include "shared.h"

#if CONFIG_NS2PAD_LED_GPIO >= 0
static void led_task(void *arg) {
    led_strip_handle_t strip = arg;
    for (int tick = 0;; tick++) {
        int64_t now = esp_timer_get_time();
        int dsu_ok = g_shared.pad_us && now - g_shared.pad_us < 1000000;
        int on;
        if (!g_shared.wifi_up) on = (tick / 10) % 2;       // 1 s 亮 1 s 灭
        else if (!dsu_ok) on = (tick / 2) % 2;            // 200 ms
        else on = 1;
        if (g_shared.mode_window) {                       // 白：现在按 BOOT 能切模式
            led_strip_set_pixel(strip, 0, 20, 20, 20);
            led_strip_refresh(strip);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        uint8_t lvl = g_shared.usb_streaming ? 40 : 6;
        if (!on) lvl = 0;
        if (g_mode == MODE_HORI) led_strip_set_pixel(strip, 0, 0, 0, lvl);
        else led_strip_set_pixel(strip, 0, 0, lvl, 0);
        led_strip_refresh(strip);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
#endif

void status_led_start(void) {
#if CONFIG_NS2PAD_LED_GPIO >= 0
    led_strip_config_t cfg = {.strip_gpio_num = CONFIG_NS2PAD_LED_GPIO, .max_leds = 1};
    led_strip_rmt_config_t rmt = {.resolution_hz = 10 * 1000 * 1000};
    led_strip_handle_t strip;
    if (led_strip_new_rmt_device(&cfg, &rmt, &strip) != ESP_OK) return;
    xTaskCreate(led_task, "led", 2048, strip, 2, NULL);
#endif
}
