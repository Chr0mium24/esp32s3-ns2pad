#!/bin/bash
# 一条命令：编译 + 刷入（+ 可选看日志）
#   ./flash.sh                 自动找串口，编译并刷
#   ./flash.sh -m              刷完接着看日志（有 UART 口看串口；单 USB 口的板子走 Wi-Fi）
#   ./flash.sh --log           只看 Wi-Fi 日志（口插在 NS2 上也能看）
#   ./flash.sh --ip 192.168.x.x  板子 IP（不给就等它的广播自己找）
#   ./flash.sh -p /dev/cu.xxx  指定串口
#   ./flash.sh --erase         先整片擦除（清掉 NVS 里记住的模式，回到编译默认）
#   ./flash.sh --build         只编译不刷
# Wi-Fi/服务端地址写在 sdkconfig.local.defaults（模板：sdkconfig.local.defaults.example）
set -euo pipefail
cd "$(dirname "$0")"

IDF_DIR="${IDF_PATH:-$HOME/.espressif/esp-idf-v5.5.6}"
PYENV="$HOME/.espressif/python_env/idf5.5_py3.12_env/bin"
PORT="" MONITOR=0 ERASE=0 BUILD_ONLY=0 BOARD_IP="" LOG_ONLY=0
while [ $# -gt 0 ]; do
	case "$1" in
	-p) PORT="$2"; shift 2 ;;
	-m | --monitor) MONITOR=1; shift ;;
	--erase) ERASE=1; shift ;;
	--build) BUILD_ONLY=1; shift ;;
	--ip) BOARD_IP="$2"; shift 2 ;;
	--log) LOG_ONLY=1; shift ;;
	*) echo "不认识的参数 $1"; exit 2 ;;
	esac
done

NETCTL=(/usr/bin/python3 -I tools/netctl.py)
IPARG=()
[ -n "$BOARD_IP" ] && IPARG=(--ip "$BOARD_IP")
[ "$LOG_ONLY" = 1 ] && exec "${NETCTL[@]}" log ${IPARG[@]+"${IPARG[@]}"}

if [ ! -f sdkconfig.local.defaults ]; then
	echo "❌ 缺 sdkconfig.local.defaults：cp sdkconfig.local.defaults.example sdkconfig.local.defaults 后填 Wi-Fi 和 Mac 的 IP"
	exit 1
fi

# IDF 环境：export.sh 按 PATH 上的 python3 找 venv，装的时候用的是 3.12
export PATH="$PYENV:$PATH"
# shellcheck disable=SC1091
. "$IDF_DIR/export.sh" >/dev/null

# defaults 文件变了才重新生成 sdkconfig（不然 sdkconfig 里的旧值会盖住新填的 Wi-Fi）
SUM=$(cat sdkconfig.defaults sdkconfig.local.defaults | shasum | cut -c1-16)
if [ ! -f sdkconfig ] || [ "$(cat build/.defaults.sum 2>/dev/null)" != "$SUM" ]; then
	echo "（配置有变，按 sdkconfig.defaults + sdkconfig.local.defaults 重新生成 sdkconfig）"
	rm -f sdkconfig
fi

idf.py build
mkdir -p build && echo "$SUM" >build/.defaults.sum
[ "$BUILD_ONLY" = 1 ] && exit 0

find_port() { ls /dev/cu.wchusbserial* /dev/cu.usbserial* /dev/cu.SLAB_USBtoUART* /dev/cu.usbmodem* 2>/dev/null | head -1 || true; }

if [ -z "$PORT" ]; then
	# 有 UART 口（CH343/CP210x）的板子：wchusbserial / usbserial。
	# 单 USB 口的板子：只有在 ROM 下载模式或第一次刷之前，原生口才是串口（usbmodem）；
	# 跑着我们的固件时它是手柄，Mac 上看不到串口 → 通过 Wi-Fi 叫它重启进下载模式
	PORT=$(find_port)
	if [ -z "$PORT" ]; then
		echo "没看到串口，试着通过 Wi-Fi 让板子进下载模式……"
		if "${NETCTL[@]}" dl ${IPARG[@]+"${IPARG[@]}"}; then
			for _ in $(seq 1 20); do sleep 0.5; PORT=$(find_port); [ -n "$PORT" ] && break; done
		fi
	fi
	if [ -z "$PORT" ]; then
		echo "❌ 没找到串口。单 USB 口的板子："
		echo "   1) 确认那根线插在这台 Mac 上（不是 NS2），并且是能传数据的线"
		echo "   2) 手动进下载模式：按住 BOOT 不放 → 按一下 RST → 松开 BOOT，再运行一次"
		exit 1
	fi
fi
echo "串口：$PORT"

[ "$ERASE" = 1 ] && idf.py -p "$PORT" erase-flash
case "$PORT" in
*usbmodem*)
	# 原生口：刷完一复位，TinyUSB 接管，串口就没了 → 日志只能走 Wi-Fi
	idf.py -p "$PORT" flash
	echo "✅ 已刷入。这个口现在是手柄了；看日志：./flash.sh --log"
	[ "$MONITOR" = 1 ] && exec "${NETCTL[@]}" log ${IPARG[@]+"${IPARG[@]}"}
	;;
*)
	if [ "$MONITOR" = 1 ]; then
		idf.py -p "$PORT" flash monitor
	else
		idf.py -p "$PORT" flash
		echo "✅ 已刷入。看日志：./flash.sh -m 或 idf.py -p $PORT monitor"
	fi
	;;
esac
