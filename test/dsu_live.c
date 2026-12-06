// 互通测试：用固件同一份 np_dsu.c 当客户端，订阅一个真 DSU 服务端（pad2dsu 或 tools/dsu_tool.py fake），
// 收 N 秒统计解析成功率，最后发一个强度 0 的 0x100003 震动包（不会真震）。
// 用法：make -C test live HOST=127.0.0.1 PORT=26760
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "np_dsu.h"

int main(int argc, char **argv) {
    const char *host = argc > 1 ? argv[1] : "127.0.0.1";
    int port = argc > 2 ? atoi(argv[2]) : DSU_PORT, secs = argc > 3 ? atoi(argv[3]) : 3;
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(port)};
    inet_pton(AF_INET, host, &to.sin_addr);
    struct timeval tv = {0, 100000};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    uint8_t buf[512];
    int got = 0, ok = 0;
    np_state st = {0};
    time_t end = time(NULL) + secs, last = 0;
    while (time(NULL) < end) {
        if (time(NULL) != last) { size_t n = dsu_build_request(buf, 0, 0xE5A2); sendto(s, buf, n, 0, (void *)&to, sizeof to); last = time(NULL); }
        ssize_t n = recv(s, buf, sizeof buf, 0);
        if (n <= 0) continue;
        got++;
        if (dsu_parse(buf, (size_t)n, &st, NULL, NULL)) ok++;
    }
    float zero[2] = {0, 0};
    size_t n = dsu_build_rumble(buf, 0, 0xE5A2, zero, zero);
    sendto(s, buf, n, 0, (void *)&to, sizeof to);
    printf("收到 %d 包，解析成功 %d；最后一包 connected=%d buttons=%06x 摇杆=(%u,%u,%u,%u) motion=%d acc=(%.2f,%.2f,%.2f)\n",
           got, ok, st.connected, st.buttons, st.lx, st.ly, st.rx, st.ry, st.has_motion, st.acc[0], st.acc[1], st.acc[2]);
    return !(got > 0 && ok == got);
}
