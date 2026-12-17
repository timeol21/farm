#!/bin/sh
# grab_once.sh — 方法③-1：纯 ffmpeg 命令行抓一张（零转码，不编译任何东西）
#
# 这个方法是什么
#   直接把板端已装的 ffmpeg（Ubuntu 官方包 4.2.7）当拍摄工具：让它读 /dev/video0 的 MJPG 流，
#   **-c:v copy** 原样搬运相机编码好的 JPEG 字节，连续写 3 秒后停止，留下的最后一个文件就是一张完整照片。
#   全程不解码、不重编码 —— 输出字节与相机输出完全一致，零损失。
#
#   为什么不写 C：本方法的目的就是"不用编译也能拍"。抓图这件事 ffmpeg 已经做得很成熟，
#   再写一遍 C 只会多一份要维护的代码。官方的 C 示例路线见 ../kernel-capture-mjpg/。
#
# 相机是"流"设备（这点必须清楚）
#   UVC 相机没有"拍一张"的原子操作，任何方法本质都是：开流 → 收若干帧 → 关流。
#   本脚本收 3 秒的帧（约 90 帧），只保留最后一帧，其余丢弃。存下来的是静止图像，不是视频。
#
# 为什么要等 3 秒
#   相机开流后自动曝光从过长曝光开始收敛，前 20 多帧偏亮。实测（2026-12-01 同一场景）：
#     -t 1s → YAVG 181（偏亮）      -t 2s → YAVG 157（仍偏亮）
#     -t 3s → YAVG 129（收敛）      -t 4s → YAVG 130（稳定）
#   所以默认 --seconds 3。
#
# 用法：
#   ./grab_once.sh                    # 1920x1080（自动取相机最大 MJPG 档）零转码抓一张
#   ./grab_once.sh --seconds 4        # 更保守
#   ./grab_once.sh --width 3840 --height 2160
#   ./grab_once.sh --out /tmp/a.jpg
#
# 输出位置（整个目录搬到任何地方都能用）：
#   1) --out → 就用这个路径
#   2) UVC_PHOTO_ROOT → $UVC_PHOTO_ROOT/ffmpeg/<YYYYMMDD_HH>/
#   3) 父目录含 docs/ → <父目录>/photo/<YYYYMMDD_HH>/
#   4) 否则            → <本目录>/photo/<YYYYMMDD_HH>/
#   成片统一落在 ffmpeg/ 子目录下（与方法①的 mjpg/、方法②的 yuyv/ 分开），便于按方法比画质。
#
# 返回码：0 成功；1 参数错误；2 ffmpeg 失败；4 分辨率探测失败；7 帧不完整

set -u

HERE="$(cd "$(dirname "$0")" && pwd)"

DEV=/dev/video0
W=auto
H=auto
RUN_SEC=3
OUT=""

# 档位探测：直接用 ffmpeg 自带的 v4l2 枚举，不依赖任何自写工具
probe_size()
{
	res="$(ffmpeg -hide_banner -f v4l2 -list_formats all -i "$DEV" 2>&1 | awk -v tag=mjpeg '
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
		echo "无法自动探测分辨率：ffmpeg 没能枚举出 mjpeg 档位" >&2
		echo "      手工看档位： ffmpeg -f v4l2 -list_formats all -i $DEV" >&2
		return 4
	fi
	W="${res%x*}"
	H="${res#*x}"
	echo "[信息] mjpeg 最大档：${W}x${H}（ffmpeg 枚举，可用 --width/--height 覆盖）" >&2
	return 0
}

photo_root()
{
	# 2026-12-09 起：photo 归各方法目录自己所有；UVC_PHOTO_ROOT 直接作为根，不再拼 /<方法>
	if [ -n "${UVC_PHOTO_ROOT:-}" ]; then
		printf '%s\n' "$UVC_PHOTO_ROOT"
		return 0
	fi
	printf '%s\n' "$2/photo"
}

while [ $# -gt 0 ]; do
	case "$1" in
		--dev)     DEV="$2";  shift 2 ;;
		--width)   W="$2";    shift 2 ;;
		--height)  H="$2";    shift 2 ;;
		--seconds) RUN_SEC="$2"; shift 2 ;;
		--out)     OUT="$2";  shift 2 ;;
		-h|--help) grep '^#' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
		*) echo "未知参数：$1" >&2; exit 1 ;;
	esac
done

if [ "$W" = "auto" ] || [ "$H" = "auto" ]; then
	probe_size || exit 4
fi

TS="$(date +%Y%m%d_%H%M%S)"
if [ -z "$OUT" ]; then
	DIR="$(photo_root ffmpeg "$HERE")/$(date +%Y%m%d_%H)"
	mkdir -p "$DIR" || exit 2
	OUT="$DIR/${TS}_ffmpeg.jpg"
fi

# 先写到 tmpfs：ffmpeg 会反复覆盖这个文件约 90 次，直接写 eMMC 是无谓磨损
TMP="${UVC_TMPDIR:-/dev/shm}"
[ -d "$TMP" ] || TMP=/tmp
CUR="$TMP/uvc_once_${TS}.jpg"
rm -f "$CUR"

ffmpeg -hide_banner -loglevel error -y \
	-f v4l2 -input_format mjpeg -video_size "${W}x${H}" -i "$DEV" \
	-c:v copy -f image2 -update 1 -t "$RUN_SEC" "$CUR"
rc=$?

if [ "$rc" -ne 0 ] || [ ! -s "$CUR" ]; then
	echo "ffmpeg 抓拍失败（设备被占用/不支持该档位/权限不足/没在出流）" >&2
	echo "      手工看档位： ffmpeg -f v4l2 -list_formats all -i $DEV" >&2
	rm -f "$CUR"
	exit 2
fi

# 完整性：帧首必须是 SOI，尾部 16 字节内必须有 EOI（-update 1 有半帧覆盖窗口）
if [ "$(head -c 2 "$CUR" | od -An -tx1 | tr -d ' \n')" != "ffd8" ] || \
   ! tail -c 16 "$CUR" | od -An -tx1 | tr -d ' \n' | grep -q 'ffd9'; then
	echo "拿到的不是完整 JPEG（半帧），再跑一次" >&2
	rm -f "$CUR"
	exit 7
fi

mkdir -p "$(dirname "$OUT")" 2>/dev/null || true
mv "$CUR" "$OUT" || exit 2

# 最后一行单独输出路径，供 OUT=$(./grab_once.sh | tail -1) 取用
echo "$OUT"
exit 0
