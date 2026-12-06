// 单 USB 口的板子：原生 USB 口给了 NS2，日志和刷机都没有线可用，所以走 Wi-Fi。
//   日志：所有 ESP_LOG 同时写进 16 KB 环形缓冲；Mac 发 "log" 订阅后，从缓冲最早处开始补发，之后实时推
//   发现：每 2 秒向 255.255.255.255 和 DSU 服务端广播一行 "ns2pad <ip> <模式>"
//   命令（UDP 文本，回复给发送方）：
//     log            订阅日志（15 秒内要再发一次续期）
//     status         一行状态
//     reboot         重启
//     dl             重启进 ROM 下载模式（原生口变回 USB-Serial-JTAG，Mac 上能直接刷，不用按键）
//     mode hori|pro  切模式并重启
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "shared.h"
#include "soc/rtc_cntl_reg.h"

#define RING 16384
#define MAX_SUB 4
#define SUB_TTL_US 15000000LL

static char s_ring[RING];
static uint32_t s_wpos;                  // 只增不减；有效数据是 [wpos-RING, wpos)
static portMUX_TYPE s_ring_lock = portMUX_INITIALIZER_UNLOCKED;
static vprintf_like_t s_orig_vprintf;

typedef struct {
    struct sockaddr_in addr;
    int64_t until;
    uint32_t rpos;
} sub_t;
static sub_t s_sub[MAX_SUB];

static int log_hook(const char *fmt, va_list ap) {
    va_list ap2;
    va_copy(ap2, ap);
    char line[256];
    int n = vsnprintf(line, sizeof line, fmt, ap2);
    va_end(ap2);
    if (n > (int)sizeof line - 1) n = sizeof line - 1;
    if (n > 0) {
        taskENTER_CRITICAL(&s_ring_lock);
        for (int i = 0; i < n; i++) s_ring[(s_wpos + i) % RING] = line[i];
        s_wpos += n;
        taskEXIT_CRITICAL(&s_ring_lock);
    }
    return s_orig_vprintf ? s_orig_vprintf(fmt, ap) : n;
}

// 从订阅者的读位置往后取，一次最多 cap 字节（日志原样发，带 ANSI 颜色码）
static size_t ring_read(uint32_t *rpos, char *out, size_t cap) {
    taskENTER_CRITICAL(&s_ring_lock);
    uint32_t w = s_wpos;
    if (w - *rpos > RING) *rpos = w - RING;          // 落后太多：丢掉被覆盖的部分
    size_t n = w - *rpos;
    if (n > cap) n = cap;
    for (size_t i = 0; i < n; i++) out[i] = s_ring[(*rpos + i) % RING];
    *rpos += n;
    taskEXIT_CRITICAL(&s_ring_lock);
    return n;
}

static void my_ip(char *buf, size_t cap) {
    esp_netif_ip_info_t ip = {0};
    esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (nif) esp_netif_get_ip_info(nif, &ip);
    snprintf(buf, cap, IPSTR, IP2STR(&ip.ip));
}

static const char *mode_name(void) { return g_mode == MODE_HORI ? "hori" : "pro"; }

static void reboot_to_download(void) {
    ESP_LOGW("netctl", "重启进下载模式：原生 USB 口会变成 USB-Serial-JTAG");
    vTaskDelay(pdMS_TO_TICKS(200));
    // TinyUSB 把内部 PHY 切给了 OTG，这两位在 RTC 域、软件复位不清；清掉让 ROM 用默认的 USB-Serial-JTAG
    CLEAR_PERI_REG_MASK(RTC_CNTL_USB_CONF_REG, RTC_CNTL_SW_HW_USB_PHY_SEL | RTC_CNTL_SW_USB_PHY_SEL);
    REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    esp_restart();
}

static void reply(int sock, const struct sockaddr_in *to, const char *s) {
    sendto(sock, s, strlen(s), 0, (const struct sockaddr *)to, sizeof *to);
}

static void handle_cmd(int sock, struct sockaddr_in *from, char *cmd) {
    char out[200];
    size_t L = strlen(cmd);
    while (L && (cmd[L - 1] == '\n' || cmd[L - 1] == '\r' || cmd[L - 1] == ' ')) cmd[--L] = 0;
    int64_t now = esp_timer_get_time();

    if (!strcmp(cmd, "log")) {
        int slot = -1;
        for (int i = 0; i < MAX_SUB; i++)
            if (s_sub[i].until > now && s_sub[i].addr.sin_addr.s_addr == from->sin_addr.s_addr &&
                s_sub[i].addr.sin_port == from->sin_port) { slot = i; break; }
        if (slot < 0) {
            for (int i = 0; i < MAX_SUB; i++) if (s_sub[i].until <= now) { slot = i; break; }
            if (slot < 0) slot = 0;
            s_sub[slot].addr = *from;
            taskENTER_CRITICAL(&s_ring_lock);
            s_sub[slot].rpos = s_wpos > RING ? s_wpos - RING : 0;   // 新订阅者：从缓冲里最早的开始补
            taskEXIT_CRITICAL(&s_ring_lock);
        }
        s_sub[slot].until = now + SUB_TTL_US;
    } else if (!strcmp(cmd, "status")) {
        int64_t age = g_shared.pad_us ? (now - g_shared.pad_us) / 1000 : -1;
        snprintf(out, sizeof out, "status mode=%s wifi=%d usb_mounted=%d streaming=%d dsu_packets=%lu last=%lldms rumble_seq=%lu uptime=%llds\n",
                 mode_name(), g_shared.wifi_up, g_shared.usb_mounted, g_shared.usb_streaming,
                 (unsigned long)g_shared.dsu_packets, age, (unsigned long)g_shared.rumble_seq, now / 1000000);
        reply(sock, from, out);
    } else if (!strcmp(cmd, "reboot")) {
        reply(sock, from, "ok reboot\n");
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_restart();
    } else if (!strcmp(cmd, "dl")) {
        reply(sock, from, "ok dl\n");
        reboot_to_download();
    } else if (!strcmp(cmd, "mode hori") || !strcmp(cmd, "mode pro")) {
        reply(sock, from, "ok mode\n");
        ns2pad_set_mode_and_reboot(cmd[5] == 'h' ? MODE_HORI : MODE_PROCON);
    } else if (L) {
        reply(sock, from, "? 命令：log status reboot dl \"mode hori\" \"mode pro\"\n");
    }
}

static void netctl_task(void *arg) {
    int sock = -1;
    int64_t last_hello = 0;
    char buf[1400];
    for (;;) {
        if (!g_shared.wifi_up) {
            if (sock >= 0) { close(sock); sock = -1; }
            vTaskDelay(pdMS_TO_TICKS(300));
            continue;
        }
        if (sock < 0) {
            sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            int one = 1;
            setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
            struct sockaddr_in me = {.sin_family = AF_INET, .sin_port = htons(CONFIG_NS2PAD_NETCTL_PORT), .sin_addr.s_addr = htonl(INADDR_ANY)};
            bind(sock, (struct sockaddr *)&me, sizeof me);
            struct timeval tv = {.tv_sec = 0, .tv_usec = 50000};
            setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            last_hello = 0;
        }
        int64_t now = esp_timer_get_time();

        if (now - last_hello > 2000000) {
            char ip[20], hello[64];
            my_ip(ip, sizeof ip);
            int n = snprintf(hello, sizeof hello, "ns2pad %s %s\n", ip, mode_name());
            struct sockaddr_in bc = {.sin_family = AF_INET, .sin_port = htons(CONFIG_NS2PAD_NETCTL_PORT), .sin_addr.s_addr = htonl(INADDR_BROADCAST)};
            sendto(sock, hello, n, 0, (struct sockaddr *)&bc, sizeof bc);
            struct sockaddr_in dsu = bc;
            if (inet_aton(CONFIG_NS2PAD_DSU_HOST, &dsu.sin_addr)) sendto(sock, hello, n, 0, (struct sockaddr *)&dsu, sizeof dsu);
            last_hello = now;
        }

        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        int n = recvfrom(sock, buf, sizeof buf - 1, 0, (struct sockaddr *)&from, &fl);
        if (n > 0) {
            buf[n] = 0;
            handle_cmd(sock, &from, buf);
        }

        now = esp_timer_get_time();
        for (int i = 0; i < MAX_SUB; i++) {
            if (s_sub[i].until <= now) continue;
            size_t m;
            int burst = 0;
            while (burst++ < 8 && (m = ring_read(&s_sub[i].rpos, buf, sizeof buf)) > 0)
                sendto(sock, buf, m, 0, (struct sockaddr *)&s_sub[i].addr, sizeof s_sub[i].addr);
        }
    }
}

// 尽早装钩子：开机日志也进缓冲，订阅后能补看
void netlog_install(void) { s_orig_vprintf = esp_log_set_vprintf(log_hook); }

void netctl_start(void) { xTaskCreatePinnedToCore(netctl_task, "netctl", 4096, NULL, 3, NULL, 0); }
