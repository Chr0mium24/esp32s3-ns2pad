# esp32s3-ns2pad

ESP32-S3 通过 USB 有线接在 Switch 2（NS2）底座上，冒充手柄；按键从 Mac 经 Wi-Fi 发过来。
输入来源是用户已有的 pad2dsu：GameSir 手柄插在 m3 上，pad2dsu 用 DSU（cemuhook）协议把它广播出来。ESP32 作为 DSU 客户端订阅 slot 0。

```
GameSir ─USB─ m3: pad2dsu ──UDP 26760──(局域网 / m5 中继)──▶ ESP32-S3 ─原生 USB─▶ NS2 底座
                    ▲                                              │
                    └──────── 0x100003 震动（Pro 模式）◀────────────┘
```

明天的实测步骤见 **[TESTING.md](TESTING.md)**。

## 两种 USB 模式

| 模式 | VID:PID | 说明 |
|---|---|---|
| HORI（默认） | 0F0D:0092 | HORIPAD S 式简单 HID，8 字节报告，不需要握手。Switch 1 免驱识别，NS2 认不认要实测 |
| Pro | 057E:2009 | 有线 Pro 手柄：0x80 握手、0x01 子命令、0x21 回复、0x30 全量输入（含 IMU）、0x10 震动。NS2 上要先打开「设置 → 手柄与配件 → Pro 手柄有线通信」 |

切换方法：按一下 RST，开机后头 3 秒灯是白色，这时按一下 BOOT，就会切到另一种模式并记进 NVS，然后自动重启。
**不能按住 BOOT 上电**：GPIO0 是启动脚，复位那一刻按着会进入 ROM 下载模式。
编译默认模式在 `idf.py menuconfig → NS2 pad → 默认 USB 模式` 里改；想清掉 NVS 里记住的模式就运行 `./flash.sh --erase`。

## 按键映射

- 面键按**位置**映射，效果与 `PAD2DSU_SWAP_ABXY=1` 一致：右 = A，下 = B，上 = X，左 = Y。
- L1/R1 → L/R，L2/R2 → ZL/ZR，Share → −，Options → +，L3/R3 → 摇杆按下。
- **Home 键**：pad2dsu 不发 PS 键，所以默认 **− 和 + 同时按 = Home**，Kconfig 里的 `NS2PAD_HOME_COMBO` 可以关掉这个组合。服务端如果发了 PS 字节或触摸板按下，会分别映射成 Home 和截图键。
- 500 ms 收不到 DSU 包就自动松开所有键（`NS2PAD_STALE_MS`），避免断网后角色一直往前跑。

## 能用的芯片

必须带 **USB-OTG**，才能冒充 USB 手柄：ESP32-S3、ESP32-S2、ESP32-P4。
ESP32-C3、ESP32-C6、ESP32-H2 和原版 ESP32 都不行。它们的 USB 口只能当下载和调试串口，Mac 上显示成「USB JTAG_serial debug unit」，当不了 HID 设备。
拿到板子先跑一次 `esptool.py -p /dev/cu.usbmodem* flash_id`，确认第一行是 `Chip is ESP32-S3`。

## 板子与引脚（按 ESP32-S3-DevKitC-1 N16R8 处理）

| 项 | 默认 | 怎么改 |
|---|---|---|
| Flash | 16 MB | `sdkconfig.defaults` 的 `CONFIG_ESPTOOLPY_FLASHSIZE_16MB`。4 MB / 8 MB 的板子改成对应选项（固件只有约 0.8 MB） |
| PSRAM | 不开 | 用不上。R8 是 Octal PSRAM，以后要用就加 `CONFIG_SPIRAM=y`、`CONFIG_SPIRAM_MODE_OCT=y` |
| 原生 USB | GPIO19/20 | 固定。板上标 **USB** 的口（或者没有 USB 转串口芯片的那个口）接 NS2 |
| 日志 / 刷机 | UART0，或 Wi-Fi | 双口板：标 **UART/COM** 的口（CH343/CP210x）接 Mac。单口板：日志走 Wi-Fi（UDP 26762，`./flash.sh --log`），刷机走原生口 |
| 模式键 | GPIO0（BOOT） | `NS2PAD_MODE_BUTTON_GPIO` |
| RGB 灯 | GPIO48 | `NS2PAD_LED_GPIO`：DevKitC v1.1 是 38，没有灯填 -1 |

所有选项都在 `idf.py menuconfig → NS2 pad`。注意 `flash.sh` 在 defaults 文件改动后会重新生成 sdkconfig，所以长期要用的值请写进 `sdkconfig.local.defaults`，写在 menuconfig 里会被覆盖。

灯语：开机 3 秒白色 = 可以按 BOOT 切模式。之后蓝色 = HORI 模式，绿色 = Pro 模式；慢闪 = 没连上 Wi-Fi，快闪 = 已连上 Wi-Fi 但没收到 DSU 包，常亮 = 正在收包；亮 = USB 已在发报告，暗 = 还没开始。

## 编译和刷机

ESP-IDF v5.5.6 已装好，在 `~/.espressif/esp-idf-v5.5.6`，m3 和 m5 上都有，Python 环境是 IDF 自己的 `~/.espressif/python_env/idf5.5_py3.12_env`。

```bash
cp sdkconfig.local.defaults.example sdkconfig.local.defaults   # 填 Wi-Fi 和 DSU 服务端 IP（不进 git）
./flash.sh -m        # 编译 + 刷 + 看日志；自动找 /dev/cu.wchusbserial* / usbserial* / usbmodem*
```

TinyUSB 会占用原生 USB 口，刷进去以后原生口上的 USB-Serial-JTAG 就没了。

**只有一个 USB 口的板子**：那个口就是原生 USB，刷机时接 Mac，测试时接 NS2，其余都走 Wi-Fi。
- `./flash.sh --log`：看日志。板子开机以来的日志会先补出来（16 KB 环形缓冲）。
- `./flash.sh`：重新刷。线插回 Mac 后，找不到串口时会通过 Wi-Fi 发 `dl`。板子先把内部 PHY 切回 USB-Serial-JTAG，再置 `RTC_CNTL_FORCE_DOWNLOAD_BOOT` 并重启，原生口就变回 `/dev/cu.usbmodem*`，接着就能刷。不用按键。
- `python3 -I tools/netctl.py status|reboot|mode-hori|mode-pro`：查状态、重启、切模式。
- 板子每 2 秒在 UDP 26762 上广播一次 `ns2pad <ip> <模式>`，用 `netctl.py find` 能找到。
- 兜底：按住 BOOT，按一下 RST，再松开 BOOT，手动进下载模式。

手动环境（不用 flash.sh 时）：

```bash
export PATH=$HOME/.espressif/python_env/idf5.5_py3.12_env/bin:$PATH && . ~/.espressif/esp-idf-v5.5.6/export.sh
```

## 目录

- `components/ns2pad_core/`：纯 C 协议层，不依赖平台。`np_dsu.c` 负责 DSU 订阅、解析和震动包；`np_hori.c` 是 HORI 描述符和报告；`np_procon.c` 是 Pro 手柄的握手/子命令状态机、虚拟 SPI、0x30/IMU 报告和 HD 震动解码。
- `main/`：`usb_pad.c` 是 TinyUSB 描述符和回调，`net_dsu.c` 是 Wi-Fi 和 DSU 收发，`main.c` 处理模式切换和状态日志，`status_led.c` 管灯，`netctl.c` 负责 Wi-Fi 日志和远程命令（单口板全靠它）。
- `test/`：`make -C test` 跑 host 单测，共 90 项，开了 ASan/UBSan。`make -C test live HOST=… PORT=…` 用固件同一份 `np_dsu.c` 去连真的 DSU 服务端。
- `tools/netctl.py`：通过 Wi-Fi 找板子、看日志、发命令（`find` `log` `status` `reboot` `dl` `mode-hori` `mode-pro`）。
- `tools/dsu_tool.py`：`probe`（检查 pad2dsu 能不能连上）、`fake`（假服务端，自动循环按键，打印收到的震动）、`relay`（DSU 中继）。只用标准库，用 `python3 -I` 运行。

## 已验证 / 未验证

**已在本机验证：**
- `idf.py build` 在 m3 和 m5 上都编译通过（ESP-IDF v5.5.6，esp_tinyusb 1.7.x，led_strip 2.5.x），零警告。
- host 单测 90/90 通过（m3、m5 各跑一遍），覆盖：DSU CRC（标准测试向量）、请求包和震动包的字节布局（偏移和 pad2dsu.swift 读取的位置逐一对照）、服务端包解析（按键位置、摇杆、陀螺、坏 CRC、截断）、HORI 报告（方向帽、Y 轴翻转）、两份描述符长度（86 和 203 字节，与真 HORIPAD、真 Pro 手柄相同）、Pro 握手 80 01/02/03/04/05、子命令 02/03/04/10/21/40 的回复、SPI 截断、回复队列溢出、0x30 计时字节和 IMU 换算、HD 震动解码、轴映射解析。
- 互通测试：host 客户端连**真 pad2dsu**（m3 的 Tailscale 地址），直连 263/263 包解析成功，经 `dsu_tool.py relay` 中继 305/305 成功；pad2dsu 日志里出现了这两个订阅者。

**没上真机，明天才知道（逐条）：**
1. 固件在真 ESP32-S3 上能不能启动：引脚、Flash 大小、RGB 灯的 GPIO 都按 DevKitC N16R8 猜的。
2. NS2 认不认 HORI 0F0D:0092。
3. NS2 跟 Pro 模式的握手能不能走完：NS2 可能会发 Switch 1 没发过的子命令，或者要求不同的回复（设备信息里的固件版本 04.33、电量字节 0x91、0x21 子命令的 MCU 回复）。没见过的子命令一律只回 ACK 0x80，日志会打印前 40 条 OUT 报告，用来排查。
4. 实现 Pro 手柄 USB 枚举和 HID 回调的那部分（`usb_pad.c`）没有在任何主机上跑过，包括控制管道 SET_REPORT 补报告 ID 的那条路径。
5. 摇杆的量程和中心：用的是 0x800 ± 0x600，配合虚拟 SPI 里的出厂校准。实际推满能不能到边、死区大小，要上机看。
6. IMU 轴向：默认 `acc "-y,x,-z"`、`gyro "y,-x,-z"` 是按「DSU 帧 → Pro 原始 IMU 帧（x 前、y 左、z 上）」推导出来的，没有核对过。方向反了就改 `NS2PAD_IMU_*_MAP`。
7. 震动回传：HD 震动的振幅表用对数曲线近似，锐度由频率映射。NS2 发的震动格式如果和 Switch 1 不同（多样本打包），强度会不准。pad2dsu 收到包后是否真的震，只能明天测。
8. 延迟和稳定性：Wi-Fi 已关省电，DSU 125 Hz，USB 8 ms 一包，端到端延迟还没测。
9. 拔插 NS2 / 底座休眠唤醒后能不能重新握手：断开时会复位状态机，但没有实测。
10. 单口板的远程下载模式（`dl`）：清 PHY 选择位再强制下载启动，这个顺序是照 IDF `usb_console.c` 和寄存器手册推出来的，没在真机上跑过。不行就退回按键进下载模式。Wi-Fi 日志已用假板子测过 Mac 端工具，固件端只编译通过。
