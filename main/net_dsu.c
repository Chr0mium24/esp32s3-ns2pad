// Wi-Fi STA + DSU 客户端：每秒向 pad2dsu 订阅一次 slot，收包更新共享状态；Pro 模式下把震动发回去。
#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "np_dsu.h"
#include "shared.h"

static const char *TAG = "dsu";

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *d = data;
        ESP_LOGW(TAG, "Wi-Fi 断开（reason %d），重连", d->reason);
        g_shared.wifi_up = 0;
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        ESP_LOGI(TAG, "拿到 IP " IPSTR, IP2STR(&e->ip_info.ip));
        g_shared.wifi_up = 1;
    }
}

static void wifi_start(void) {
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL));
    wifi_config_t wc = {0};
    strlcpy((char *)wc.sta.ssid, CONFIG_NS2PAD_WIFI_SSID, sizeof wc.sta.ssid);
    strlcpy((char *)wc.sta.password, CONFIG_NS2PAD_WIFI_PASSWORD, sizeof wc.sta.password);
    wc.sta.threshold.authmode = strlen(CONFIG_NS2PAD_WIFI_PASSWORD) ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE);     // 省电模式会让下行包攒着到，摇杆一卡一卡
    if (!strlen(CONFIG_NS2PAD_WIFI_SSID)) ESP_LOGE(TAG, "没配 Wi-Fi SSID：填 sdkconfig.local.defaults 后重编");
}

static int resolve(struct sockaddr_in *to) {
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM}, *res = NULL;
    char port[8];
    snprintf(port, sizeof port, "%d", CONFIG_NS2PAD_DSU_PORT);
    if (getaddrinfo(CONFIG_NS2PAD_DSU_HOST, port, &hints, &res) != 0 || !res) return 0;
    memcpy(to, res->ai_addr, sizeof *to);
    freeaddrinfo(res);
    return 1;
}

static void set_pad(const np_state *s, int64_t now) {
    taskENTER_CRITICAL(&g_shared.lock);
    g_shared.pad = *s;
    if (now) { g_shared.pad_us = now; g_shared.dsu_packets++; }
    taskEXIT_CRITICAL(&g_shared.lock);
}

static void dsu_task(void *arg) {
    uint32_t client_id;
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    client_id = (uint32_t)mac[2] << 24 | mac[3] << 16 | mac[4] << 8 | mac[5];

    int sock = -1;
    struct sockaddr_in server = {0};
    int64_t last_req = 0, last_rumble_tx = 0;
    uint32_t sent_seq = 0;
    int rumble_nonzero = 0, stale_logged = 0, first_logged = 0;
    uint8_t buf[256];

    for (;;) {
        if (!g_shared.wifi_up) {
            if (sock >= 0) { close(sock); sock = -1; }
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        if (sock < 0) {
            if (!resolve(&server)) {
                ESP_LOGE(TAG, "解析不了 DSU 服务端 %s", CONFIG_NS2PAD_DSU_HOST);
                vTaskDelay(pdMS_TO_TICKS(2000));
                continue;
            }
            sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            struct timeval tv = {.tv_sec = 0, .tv_usec = 4000};
            setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            ESP_LOGI(TAG, "订阅 %s:%d slot %d", inet_ntoa(server.sin_addr), CONFIG_NS2PAD_DSU_PORT, CONFIG_NS2PAD_DSU_SLOT);
            last_req = 0;
        }
        int64_t now = esp_timer_get_time();

        if (now - last_req >= 1000000) {     // 每秒续一次订阅（pad2dsu 10 秒过期）
            size_t n = dsu_build_request(buf, CONFIG_NS2PAD_DSU_SLOT, client_id);
            sendto(sock, buf, n, 0, (struct sockaddr *)&server, sizeof server);
            last_req = now;
        }

        int n = recv(sock, buf, sizeof buf, 0);
        now = esp_timer_get_time();
        if (n > 0) {
            np_state s; int slot;
            if (dsu_parse(buf, (size_t)n, &s, &slot, NULL) && slot == CONFIG_NS2PAD_DSU_SLOT) {
#if CONFIG_NS2PAD_HOME_COMBO
                s.buttons = np_home_combo(s.buttons);
#endif
                set_pad(&s, now);
                if (!first_logged) { ESP_LOGI(TAG, "收到第一个 DSU 数据包 ✅（connected=%d motion=%d）", s.connected, s.has_motion); first_logged = 1; }
                stale_logged = 0;
            }
        }

        // 超时松键：网络断了不能让角色一直往前跑
        int64_t pad_us = g_shared.pad_us;
        if (pad_us && now - pad_us > (int64_t)CONFIG_NS2PAD_STALE_MS * 1000 && !stale_logged) {
            np_state z; np_state_neutral(&z);
            set_pad(&z, 0);
            ESP_LOGW(TAG, "%d ms 没收到 DSU 包，松开所有键", CONFIG_NS2PAD_STALE_MS);
            stale_logged = 1;
        }

#if CONFIG_NS2PAD_RUMBLE_BACK
        if (g_mode == MODE_PROCON) {
            np_rumble r; uint32_t seq;
            taskENTER_CRITICAL(&g_shared.lock);
            r = g_shared.rumble; seq = g_shared.rumble_seq;
            taskEXIT_CRITICAL(&g_shared.lock);
            int nonzero = r.intensity[0] > 0.001f || r.intensity[1] > 0.001f;
            // 变了就发（最快 20 ms 一包）；持续震动每 100 ms 续一包（pad2dsu 每包只震 0.3 s）；停了补发一个 0
            int changed = seq != sent_seq && (nonzero || rumble_nonzero);
            if ((changed && now - last_rumble_tx >= 20000) || (nonzero && now - last_rumble_tx >= 100000)) {
                size_t m = dsu_build_rumble(buf, CONFIG_NS2PAD_DSU_SLOT, client_id, r.intensity, r.sharpness);
                sendto(sock, buf, m, 0, (struct sockaddr *)&server, sizeof server);
                last_rumble_tx = now;
                rumble_nonzero = nonzero;
                sent_seq = seq;
            } else if (seq != sent_seq && !nonzero && !rumble_nonzero) {
                sent_seq = seq;      // 一直是 0：不用发
            }
        }
#endif
    }
}

void net_dsu_start(void) {
    wifi_start();
    xTaskCreatePinnedToCore(dsu_task, "dsu", 4096, NULL, 5, NULL, 0);
}
