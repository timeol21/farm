#!/bin/sh
# grab_frame.sh —— 方法① kernel-capture-mjpg 的「单帧取图」
#
# 一次调用 = 起流 → 锁焦 → 取一帧 → 关流。适合"拍一张就走"。
# 如果要连拍、或反复试参数，用 ./grab_stream.sh（起一次流，之后每张只拷内存）。
#
# 用法：
#   ./grab_frame.sh [--size 4656x3496] [--focus N|auto] [--warm 6]
#                   [--out /path/x.jpg] [--min-sharp 20] [--keep-stream]
#
#   --focus N     临时指定马达位置（不写配置）；默认用 focus_profiles.conf 里本机存档
#   --warm N      锁焦前的自动对焦预热秒数（默认 6；实测 <4 秒会锁不上）
#   --min-sharp X 中心区 sobel 门槛，低于它返回 5（默认 0 = 只报数不判定）
#   --keep-stream 取完不关流（后续可继续 ./grab_stream.sh photo）
#
# 返回码：0 成功；2 起流/取帧失败；3 设备被别的程序占用；5 锐度未达标
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
SIZE=4656x3496
FOCUS=""
WARM=6
OUT=""
MINSHARP=0
KEEP=0
while [ $# -gt 0 ]; do
	case "$1" in
		--size)      SIZE="$2"; shift 2 ;;
		--focus)     FOCUS="$2"; shift 2 ;;
		--warm)      WARM="$2"; shift 2 ;;
		--out)       OUT="$2"; shift 2 ;;
		--min-sharp) MINSHARP="$2"; shift 2 ;;
		--keep-stream) KEEP=1; shift ;;
		*) echo "Unknown option: $1" >&2; exit 1 ;;
	esac
done

started=0
if ! "$HERE/grab_stream.sh" status > /dev/null 2>&1; then
	# 设备被别的程序（方法②③或旧进程）占着时，先明确报错，不要抢
	if [ -f /dev/shm/uvc_yuyv.pid ] || [ -f /dev/shm/uvc_stream.pid ]; then
		echo "Error: another stream is running. Stop it first (grab_stream.sh stop / stream.sh stop)" >&2
		exit 3
	fi
	if [ -n "${FOCUS:-}" ]; then
		"$HERE/grab_stream.sh" start --size "$SIZE" --focus "$FOCUS" --warm "$WARM" || exit 2
	else
		"$HERE/grab_stream.sh" start --size "$SIZE" --warm "$WARM" || exit 2
	fi
	started=1
fi

if [ -n "${OUT:-}" ]; then
	"$HERE/grab_stream.sh" photo --out "$OUT" --min-sharp "$MINSHARP"
else
	"$HERE/grab_stream.sh" photo --min-sharp "$MINSHARP"
fi
rc=$?

if [ "$started" = 1 ] && [ "$KEEP" = 0 ]; then
	"$HERE/grab_stream.sh" stop > /dev/null 2>&1 || true
fi
exit $rc
