#!/bin/sh
# grab_uvc.sh — UVC 单帧抓拍编排脚本(路线 X:纯官方工具,零行图像处理自写代码)
#
# 本脚本只做"接线",不含任何图像处理逻辑。每个功能步骤由官方工具完成:
#   capture : Linux 内核官方示例 capture.c(v5.10)编译产物
#             出处: Documentation/userspace-api/media/v4l/capture.c.rst @ v5.10
#             许可: "This program can be used and distributed without restrictions."
#             本地补丁: 仅 4 行常量(640x480 -> 1920x1080;select 超时 2s -> 8s),见 patches/
#   tail    : GNU coreutils 官方工具(系统自带),取最后一帧
#   ffmpeg  : Ubuntu 官方源 ffmpeg 4.2.7(板端已装),YUYV -> JPEG q=2
#   wc      : GNU coreutils 官方工具,帧完整性校验
#
# 像素格式: YUYV(V4L2_PIX_FMT_YUYV),每像素 2 字节,4:2:2
# 出处: https://www.kernel.org/doc/html/v5.10/userspace-api/media/v4l/yuv-formats.html
#
# 用法:
#   ./grab_uvc.sh [--dev /dev/video0] [--width 1920] [--height 1080]
#                 [--count 2] [--quality 2] [--bin ./capture]
#                 [--out /path/to/x.jpg] [--keep-raw]
#
# 返回码(对齐 check_cam_uvc 约定):
#   0 成功落盘; 1 参数错误; 2 打不开设备/抓拍失败; 4 格式协商异常;
#   6 ffmpeg 转码失败; 7 无完整帧

set -u

DEV=/dev/video0
W=1920
H=1080
COUNT=2
QUAL=2
BIN="$(dirname "$0")/capture"
OUT=""
KEEP_RAW=0

while [ $# -gt 0 ]; do
	case "$1" in
		--dev)      DEV="$2";      shift 2 ;;
		--width)    W="$2";        shift 2 ;;
		--height)   H="$2";        shift 2 ;;
		--count)    COUNT="$2";    shift 2 ;;
		--quality)  QUAL="$2";     shift 2 ;;
		--bin)      BIN="$2";      shift 2 ;;
		--out)      OUT="$2";      shift 2 ;;
		--keep-raw) KEEP_RAW=1;    shift ;;
		-h|--help)  grep '^#' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
		*) echo "未知参数: $1" >&2; exit 1 ;;
	esac
done

# YUYV 每像素 2 字节(官方格式定义);-c N 抓 N 帧,tail 取最后一帧
FRAMESIZE=$(( W * H * 2 ))
TS="$(date +%Y%m%d_%H%M%S)"

if [ -z "$OUT" ]; then
	ROOT="$(dirname "$0")"
	DIR="$ROOT/photo/uvc/$(date +%Y%m%d_%H)"
	mkdir -p "$DIR" || exit 2
	OUT="$DIR/${TS}_uvc.jpg"
fi

ALL="/dev/shm/uvc_${TS}.all"
RAW="/dev/shm/uvc_${TS}.yuv"
# 中间文件默认放 tmpfs(/dev/shm),避免 12MB 级裸帧写 eMMC;
# 环境变量 UVC_TMPDIR 可覆盖,目录不存在时回退 /tmp
TMP="${UVC_TMPDIR:-/dev/shm}"
[ -d "$TMP" ] && ALL="$TMP/uvc_${TS}.all" && RAW="$TMP/uvc_${TS}.yuv"

# 第 1 步: 官方示例抓 COUNT 帧原始 YUYV(-o 原样写 stdout)
"$BIN" -d "$DEV" -f -c "$COUNT" -o > "$ALL"
if [ $? -ne 0 ]; then
	echo "capture 抓拍失败(设备不存在/被占用/权限不足), 见上方错误" >&2
	rm -f "$ALL"
	exit 2
fi

# 第 2 步: tail 取最后一帧(等价于丢前 COUNT-1 帧, 防陈旧画面)
tail -c "$FRAMESIZE" "$ALL" > "$RAW"
rm -f "$ALL"

# 第 3 步: 帧完整性校验(裸帧字节数必须恰为 W*H*2)
ACTUAL="$(wc -c < "$RAW")"
if [ "$ACTUAL" -ne "$FRAMESIZE" ]; then
	echo "帧不完整: 期望 $FRAMESIZE 字节, 实得 $ACTUAL 字节" >&2
	rm -f "$RAW"
	exit 7
fi

# 第 4 步: ffmpeg 由 YUYV 裸帧编码 JPEG(与交接文档 10.4 节实测命令一致)
ffmpeg -y -f rawvideo -pix_fmt yuyv422 -s "${W}x${H}" -i "$RAW" -q:v "$QUAL" "$OUT" > /dev/null 2> "${RAW}.log"
if [ $? -ne 0 ]; then
	echo "ffmpeg 编码失败:" >&2
	cat "${RAW}.log" >&2
	rm -f "$RAW" "${RAW}.log"
	exit 6
fi
rm -f "${RAW}.log"

if [ ! -s "$OUT" ]; then
	echo "输出文件为空: $OUT" >&2
	rm -f "$RAW"
	exit 7
fi

[ "$KEEP_RAW" -eq 1 ] && echo "原始 YUYV 已保留: $RAW ($(wc -c < "$RAW") 字节)" >&2 || rm -f "$RAW"

# 最后一行单独输出路径, 供脚本 $(...) 取用
echo "$OUT"
exit 0
