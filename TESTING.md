# 明天怎么测（NS2 真机）

思路是一段一段往上接：先用**假 DSU 服务端**（自动循环按键）只测「ESP32 ↔ NS2」这一段，确认通了再接真手柄。
下面默认板子插在 **m5** 旁边刷机，工程在 m5 的 `~/Codes/embedded/esp32s3-ns2pad`（已同步，已在 m5 上编译通过）。

## 0. 准备（约 5 分钟）

先看板子有几个 USB 口：

- **两个口**（丝印 UART/COM + USB）：UART 口接 m5（供电、刷机、看日志），USB 口待会儿接 NS2 底座。
- **只有一个口**（多半丝印就是 USB，旁边没有 CH343/CP2102 这类转串口芯片）：这个口就是原生 USB。刷机时接 m5，测试时拔下来接 NS2。接 NS2 以后看日志、切模式、重新刷机都走 Wi-Fi，**不用按任何键**：
  - 看日志：`./flash.sh --log`。开机以来的日志会先补出来，最多 16 KB。
  - 切模式：`python3 -I tools/netctl.py mode-pro` 或 `mode-hori`。
  - 重新刷：线插回 m5，运行 `./flash.sh`。找不到串口时，它会通过 Wi-Fi 让板子重启进下载模式，然后接着刷。
  - 板子的 IP 不用填，它每 2 秒会在 UDP 26762 上广播一次（`python3 -I tools/netctl.py find`）。

单口板**第一次**刷：插上 m5 后运行 `ls /dev/cu.usbmodem*`。没有这个设备，说明出厂程序占了 USB，先手动进一次下载模式：按住 BOOT 不放，按一下 RST，再松开 BOOT。

```bash
cd ~/Codes/embedded/esp32s3-ns2pad
cp sdkconfig.local.defaults.example sdkconfig.local.defaults
ipconfig getifaddr en0          # m5 的局域网 IP，填进 CONFIG_NS2PAD_DSU_HOST
```

在 `sdkconfig.local.defaults` 里填：Wi-Fi 名称和密码（ESP32 只支持 2.4 GHz），`CONFIG_NS2PAD_DSU_HOST` 填 m5 的 IP。
后面假服务端和中继都跑在 m5 的 26760 端口上，所以中途换输入源**不用重刷**。

## 1. 刷机

```bash
./flash.sh -m
```

日志里应该依次看到：
- `模式：HORI 0F0D:0092`
- `拿到 IP 192.168.x.x`
- `订阅 <m5 IP>:26760 slot 0`

这时还没开服务端，灯是蓝色快闪。按 `Ctrl-]`（单口板是 `Ctrl-C`）退出监视，板子会继续运行。

单口板刷完以后，这个口会变成手柄（Mac 的「系统信息 → USB」里能看到 HORIPAD S），所以 `-m` 会自动改用 Wi-Fi 看日志。拿到 IP 之前的那几行也在缓冲里，订阅后会补出来。

## 2. 起假服务端（另开一个终端）

```bash
python3 -I tools/dsu_tool.py fake
```

出现 `新订阅者 ('192.168.x.x', …)` 就说明 ESP32 连上了，灯变成蓝色常亮（暗）。
第一次运行时 macOS 可能弹出「允许 python3 接收传入连接」，要点允许。

## 3. 测 HORI 模式（第一个问题：NS2 认不认）

1. 板子的 **USB** 口接 NS2 底座，或者主机侧面的 USB-C 口。单口板就把这根线从 m5 拔下来，改插 NS2，再在 m5 上运行 `./flash.sh --log` 看日志。
2. 灯变亮 = 主机已经枚举了设备（`usb_mounted=1`）。
3. 在 NS2 上打开「手柄 → 更改握法/顺序」，或者停在主页看有没有反应。假服务端每秒按一个键：A → B → X → Y → 十字键上 → 左摇杆向右 → 右摇杆向上 → L+R → 松开。L+R 那一拍正好能在握法/顺序界面里注册手柄。
4. 记录结果：能识别 / 枚举了但没反应 / 完全没枚举。完全没枚举时，日志里不会出现 `USB 已被主机枚举`。双口板看串口，单口板看 `./flash.sh --log`。

## 4. 测 Pro 模式

1. 在 NS2 上打开「设置 → 手柄与配件 → **Pro 手柄有线通信**」。
2. 切换模式：在 m5 上运行 `python3 -I tools/netctl.py mode-pro`，板子会记住模式并自动重启。也可以手动按键：按一下 RST，等灯变白（约 0.5 秒），在白灯的 3 秒内按一下 BOOT。之后灯是绿色。
3. 看日志。双口板用 `./flash.sh -m`，单口板用 `./flash.sh --log`：
   - 应该出现 `OUT #1: 80 01`、`80 02`……若干条 `01 xx (子命令)` 和 `子命令 0x02/0x10/...`，最后是 **`Pro 握手完成，开始推 0x30 ✅`**，灯变亮绿。
   - 握手卡住时，**把前 40 条 OUT 日志整段复制下来**。看最后一条是哪个子命令，就知道 NS2 在等什么回复，按它改 `components/ns2pad_core/np_procon.c` 的 `subcommand()`。
4. 跟第 3 步一样看按键能不能用，Pro 模式下也是 L+R 注册。

## 5. 接真手柄（pad2dsu）

假服务端按 `Ctrl-C` 停掉，换成下面两种情况之一：

**情况 A：ESP32 和 pad2dsu 所在的 Mac 不在同一个局域网**（比如 GameSir 在新加坡的 m3 上，NS2 在 m5 旁边）。在 m5 上跑中继，转发到 m3 的 Tailscale 地址：

```bash
python3 -I tools/dsu_tool.py relay 100.83.83.104
```

m3 上的 pad2dsu 现在就是绑在 Tailscale 地址上运行的，环境变量是 `PAD2DSU_SWAP_ABXY=1 PAD2DSU_GYRO_DZ=0 PAD2DSU_BIAS_TRACK=3`，不用改。

**情况 B：手柄和 ESP32 在同一个局域网**。在接手柄的那台 Mac 上，让 pad2dsu 监听所有网卡。这样 Tailscale 上的 m5 nxnative 也照样能连：

```bash
~/scripts/pad2dsu.sh stop
```

```bash
PAD2DSU_SWAP_ABXY=1 PAD2DSU_GYRO_DZ=0 PAD2DSU_BIAS_TRACK=3 ~/scripts/pad2dsu.sh start --bind 0.0.0.0
```

然后把 `CONFIG_NS2PAD_DSU_HOST` 改成那台 Mac 的局域网 IP，重新运行 `./flash.sh`。

两种情况都可以先在任意一台机器上运行 `python3 -I tools/dsu_tool.py probe <IP>`，按几个键，看服务端有没有回包。

按键检查：右 = A、下 = B、上 = X、左 = Y（按**位置**，不按印字），**− 和 + 同时按 = Home**。

## 6. 震动（Pro 模式，加分项）

触发震动：在「手柄 → 寻找手柄」里选中这个手柄，或者在 Pro 模式下进一个有震动的游戏。
- 用假服务端时，它的终端会打印 `← (...) 震动 L=0.xx/0.xx R=...`，说明 NS2 → ESP32 → UDP 这一段通了。
- 用 pad2dsu 时，m3 的 `~/scripts/pad2dsu.sh logs` 里出现 `收到第一个震动包 ✅`，GameSir 会震。
- 只用 HORI 模式时没有震动，这是 HORI 协议本身就没有的。

## 7. 体感（Pro 模式）

打开「设置 → 手柄与配件 → 校准体感操作」，或者找一个用陀螺仪瞄准的游戏。
如果方向不对（比如左右转变成上下、或者方向反了），就改 `sdkconfig.local.defaults` 里的映射再重刷：

```
CONFIG_NS2PAD_IMU_ACC_MAP="-y,x,-z"
CONFIG_NS2PAD_IMU_GYRO_MAP="y,-x,-z"
```

格式是 `out[i] = 符号 × in[轴]`。先修陀螺仪：哪个轴反了就翻哪个轴的符号，哪两个轴串了就把它们对调。

## 排查表

| 现象 | 看什么 |
|---|---|
| 灯慢闪 | Wi-Fi 没连上：SSID 和密码不对，或者是 5 GHz 网络 |
| 灯快闪 | 没收到 DSU 包：`CONFIG_NS2PAD_DSU_HOST` 填错，服务端没起，或者 Mac 防火墙拦了 |
| 灯一直不亮 | RGB 灯不在 GPIO48（v1.1 板子是 38）。不影响功能，看日志就行 |
| `USB 已被主机枚举` 一直不出现 | 线插在 UART 口上，没插原生 USB 口；或者线只能充电不能传数据 |
| 刷机连不上 | 单口板先确认线插在 m5 上而不是 NS2。然后按住 BOOT，按一下 RST，松开 BOOT，重新运行 `./flash.sh` |
| `./flash.sh --log` 找不到板子 | 板子没连上 Wi-Fi（看灯是不是慢闪），或者 m5 和板子不在同一个网段，这时加 `--ip 板子IP`（路由器后台能查到） |
| 远程进下载模式以后，m5 上一直不出现 usbmodem | 线插在 NS2 上，不在 m5 上；或者 ROM 没切回 USB-Serial-JTAG（这条路径没上过真机）。拔下来重插就会正常启动，再改用按键进下载模式 |
| 摇杆推不满或者漂 | 改 `np_procon.c` 的 `STICK_SPAN`，或者在 NS2 上做一次摇杆校准 |

## 测完带回来的信息

1. HORI：识别 / 枚举了但没反应 / 不枚举。
2. Pro：握手有没有完成。没完成就带上那 40 条 OUT 日志。
3. 按键、摇杆、Home 组合是否都对。
4. 震动、体感是否正常，方向对不对。
5. 主观延迟感受。
