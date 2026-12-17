#!/bin/sh
# grab.sh — 方法②：内核官方 capture.c 抓 YUYV 裸帧 → ffmpeg 编码 JPEG（清晰优先）
#
# 本脚本只做"接线"，不含任何图像算法。每个步骤由官方工具完成：
#   build/capture : Linux 内核官方示例 capture.c(v5.10) 编译产物
#                   出处：Documentation/userspace-api/media/v4l/capture.c.rst @ v5.10
#                   许可："This program can be used and distributed without restrictions."
#                   本地补丁：常量(640x480 -> 1920x1080；select 超时 2s -> 8s)
#                             + 新增 -s WxH 传参，见 patches/
#   dd            : GNU coreutils，按固定帧长切出第 K 帧
#   ffmpeg        : signalstats 逐帧测平均亮度 YAVG（只测量不改像素）
#                   rawvideo -> JPEG q=2（把选中的那一帧编码成 JPEG）
#
# 为什么需要"选帧"（2026-11-30 实测）：
#   相机开流后自动曝光(AE)从过长曝光开始收敛，逐帧实测 YAVG：
#     帧1=236 帧8=232 帧12=213 帧16=185 帧20=157 帧24=133
#   只抓 2 帧取"最后一帧"，等于永远取到 AE 还没收敛的那张 → 整幅过曝发白。
#   因此默认抓 24 帧，逐帧测 YAVG，挑最接近目标亮度的那一帧。
#
# 像素格式：YUYV(V4L2_PIX_FMT_YUYV)，每像素 2 字节，4:2:2
#
# 用法：
#   ./grab.sh [--dev /dev/video0] [--width auto|1920] [--height auto|1080]
#             [--count 24] [--target-luma 140] [--no-auto-exposure]
#             [--quality 2] [--bin build/capture]
#             [--out /path/to/x.jpg] [--keep-raw]
#
# 输出位置（整个目录搬到任何地方都能用）：
#   1) 给了 --out         → 就用这个路径
#   2) 设了 UVC_PHOTO_ROOT → $UVC_PHOTO_ROOT/<方法>/<YYYYMMDD_HH>/
#   3) 父目录含 docs/     → 视为在 check_cam_uvc 树内，用 <父目录>/photo/<方法>/<YYYYMMDD_HH>/
#   4) 以上都不满足       → 用 <本目录>/photo/<方法>/<YYYYMMDD_HH>/
#   <方法> 取 mjpg / yuyv / ffmpeg —— 不同方法的成片分开存，方便逐方法比画质。
#
# 返回码：0 成功；1 参数错误；2 打不开设备/抓拍失败；4 分辨率探测失败；
#         6 ffmpeg 编码失败；7 无完整帧

set -u

HERE="$(cd "$(dirname "$0")" && pwd)"

DEV=/dev/video0
W=1920
H=1080
COUNT=24
QUAL=2
TARGET=140
AUTOEXP=1
BIN="$HERE/build/capture"
OUT=""
KEEP_RAW=0

# 输出根：见文件头"输出位置"四级规则（--out / UVC_PHOTO_ROOT / 树根 / 本目录）
photo_root()
{
	# 2026-12-09 起：photo 归各方法目录自己所有；UVC_PHOTO_ROOT 直接作为根，不再拼 /<方法>
	if [ -n "${UVC_PHOTO_ROOT:-}" ]; then
		printf '%s\n' "$UVC_PHOTO_ROOT"
		return 0
	fi
	printf '%s\n' "$2/photo"
}

# 档位探测：用 ffmpeg 自带的 v4l2 枚举（-list_formats all），不依赖任何自写工具。
# 输出示例：] Compressed:  mjpeg : Motion-JPEG : 1920x1080 1280x960 ...
probe_size()
{
	fmt="$1"                                  # mjpeg / yuyv422
	res="$(ffmpeg -hide_banner -f v4l2 -list_formats all -i "$DEV" 2>&1 | awk -v tag="$fmt" '
		index($0, tag) {
			for (i = 1; i <= NF; i++) {
				if ($i ~ /^[0-9]+x[0-9]+$/) {
					split($i, a, "x")
					area = a[1] * a[2]
					if (area > best) { best = area; bw = a[1]; bh = a[2] }
				}
			}
		}
		END { if (best > 0) print bw "x" bh }')"
	if [ -z "$res" ]; then
		echo "无法自动探测分辨率：ffmpeg 没能枚举出 $fmt 档位" >&2
		echo "      该相机可能不支持 $fmt，或设备节点选错" >&2
		echo "      手工看档位： ffmpeg -f v4l2 -list_formats all -i $DEV" >&2
		return 4
	fi
	W="${res%x*}"
	H="${res#*x}"
	echo "[信息] $fmt 最大档：${W}x${H}（ffmpeg 枚举，可用 --width/--height 覆盖）" >&2
	return 0
}

while [ $# -gt 0 ]; do
	case "$1" in
		--dev)      DEV="$2";      shift 2 ;;
		--width)    W="$2";        shift 2 ;;
		--height)   H="$2";        shift 2 ;;
		--count)    COUNT="$2";    shift 2 ;;
		--quality)  QUAL="$2";     shift 2 ;;
		--target-luma) TARGET="$2"; shift 2 ;;
		--no-auto-exposure) AUTOEXP=0; shift ;;
		--bin)      BIN="$2";      shift 2 ;;
		--out)      OUT="$2";      shift 2 ;;
		--keep-raw) KEEP_RAW=1;    shift ;;
		-h|--help)  sed -n '2,$p' "$0" | grep '^#' | sed 's/^# \{0,1\}//'; exit 0 ;;
		*) echo "未知参数：$1" >&2; exit 1 ;;
	esac
done

if [ "$W" = "auto" ] || [ "$H" = "auto" ]; then
	probe_size yuyv422 || exit 4
fi

if [ ! -x "$BIN" ]; then
	echo "找不到抓拍程序：$BIN" >&2
	echo "      先在本目录执行 ./build.sh" >&2
	exit 2
fi

# YUYV 每像素 2 字节
FRAMESIZE=$(( W * H * 2 ))

# 带宽体检：YUYV 是未压缩的，一帧 W*H*2 字节。USB2 实测有效带宽约 15~20 MB/s，
# 所以 4MP 以上（单帧 >8 MB）在 USB2 上基本跑不动，必须提前讲清楚，别让用户等超时。
if [ "$FRAMESIZE" -gt 8388608 ]; then
	echo "[警告] 该档位单帧 $(( FRAMESIZE / 1048576 )) MB（${W}x${H}×2 字节），USB2 有效带宽只有 15~20 MB/s：" >&2
	echo "       4MP 以上在 USB2 上跑不动，会等到 timeout 后退出（rc=2）。" >&2
	echo "       建议改用方法①（同一相机 MJPG 零转码，体积约 1/10，16MP 也能拍）。" >&2
	echo "       相机接在 USB3 口上可以继续。" >&2
fi
TS="$(date +%Y%m%d_%H%M%S)"

if [ -z "$OUT" ]; then
	DIR="$(photo_root yuyv "$HERE")/$(date +%Y%m%d_%H)"
	mkdir -p "$DIR" || exit 2
	OUT="$DIR/${TS}_yuyv.jpg"
fi

# 中间文件默认放 tmpfs，避免 100MB 级裸帧反复写 eMMC
TMP="${UVC_TMPDIR:-/dev/shm}"
[ -d "$TMP" ] || TMP=/tmp
ALL="$TMP/uvc_${TS}.all"
RAW="$TMP/uvc_${TS}.yuv"

# 第 1 步：官方示例抓 COUNT 帧原始 YUYV（-o 原样写 stdout；-s 传入要协商的分辨率）
"$BIN" -d "$DEV" -f -s "${W}x${H}" -c "$COUNT" -o > "$ALL"
if [ $? -ne 0 ]; then
	echo "capture 抓拍失败（设备不存在/被占用/权限不足/不支持该分辨率），见上方错误" >&2
	rm -f "$ALL"
	exit 2
fi

# 第 2 步：统计实际抓到的完整帧数
TOTAL="$(wc -c < "$ALL")"
NFRAME=$(( TOTAL / FRAMESIZE ))
if [ "$NFRAME" -lt 1 ]; then
	echo "流内无完整帧：共 $TOTAL 字节，单帧需 $FRAMESIZE 字节" >&2
	rm -f "$ALL"
	exit 7
fi

# 第 3 步：选帧 —— 逐帧测平均亮度，取最接近目标亮度的一帧
PICK=$NFRAME
PICKY=""
if [ "$AUTOEXP" -eq 1 ] && [ "$NFRAME" -ge 2 ]; then
	# 先缩到 320x180 再测，速度快一个数量级；下游切帧仍是原始全尺寸，画质不受影响
	LUMA="$(ffmpeg -hide_banner -f rawvideo -pix_fmt yuyv422 -s "${W}x${H}" -i "$ALL" \
		-vf "scale=320:180,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" \
		-f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | cut -d= -f2)"
	if [ -n "$LUMA" ]; then
		PICK="$(printf '%s\n' "$LUMA" | awk -v t="$TARGET" '
			BEGIN { best = -1; k = 1; i = 0 }
			{
				i++
				d = $1 - t
				if (d < 0) d = -d
				if (best < 0 || d < best) { best = d; k = i }
			}
			END { print k }')"
		PICKY="$(printf '%s\n' "$LUMA" | sed -n "${PICK}p")"
		[ "$PICK" -gt "$NFRAME" ] && PICK=$NFRAME
		echo "[信息] 共抓到 $NFRAME 帧，选中第 $PICK 帧（YAVG=${PICKY:-?}，目标=$TARGET）" >&2
	else
		echo "[警告] 亮度测量失败，退回取最后一帧" >&2
	fi
fi

# 第 4 步：按固定帧长切出选中的那一帧
dd if="$ALL" of="$RAW" bs="$FRAMESIZE" skip=$(( PICK - 1 )) count=1 2>/dev/null
rm -f "$ALL"

# 第 5 步：帧完整性校验（裸帧字节数必须恰为 W*H*2）
ACTUAL="$(wc -c < "$RAW")"
if [ "$ACTUAL" -ne "$FRAMESIZE" ]; then
	echo "帧不完整：期望 $FRAMESIZE 字节，实得 $ACTUAL 字节" >&2
	rm -f "$RAW"
	exit 7
fi

# 第 6 步：ffmpeg 由 YUYV 裸帧编码 JPEG
ffmpeg -y -f rawvideo -pix_fmt yuyv422 -s "${W}x${H}" -i "$RAW" -q:v "$QUAL" "$OUT" \
	> /dev/null 2> "${RAW}.log"
if [ $? -ne 0 ]; then
	echo "ffmpeg 编码失败：" >&2
	cat "${RAW}.log" >&2
	rm -f "$RAW" "${RAW}.log"
	exit 6
fi
rm -f "${RAW}.log"

if [ ! -s "$OUT" ]; then
	echo "输出文件为空：$OUT" >&2
	rm -f "$RAW"
	exit 7
fi

[ "$KEEP_RAW" -eq 1 ] && echo "原始 YUYV 已保留：$RAW ($(wc -c < "$RAW") 字节)" >&2 || rm -f "$RAW"

# 最后一行单独输出路径，供 OUT=$(./grab.sh | tail -1) 取用
echo "$OUT"
exit 0
