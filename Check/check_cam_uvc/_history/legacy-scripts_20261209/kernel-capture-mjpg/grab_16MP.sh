#!/bin/sh
# grab_16MP.sh — 方法①（MJPG 零转码）16MP 取图：自动对焦机型专用
#
# 适用：16MP 自动对焦 UVC（如 Sonix 0c45:636d，4656×3496）。
# 输出：相机原始 JPEG 字节（零转码），落 photo/<YYYYMMDD_HH>/
#
# ── 为什么不能照搬 2MP 的参数（2026-12-03 实测） ───────────────────────
#   16MP 相机开流后**前 30 帧对焦在来回搜索**：sobel 20.1 → 28.9 波动 40%，帧 31 后才锁死。
#   按亮度挑帧只认曝光不认对焦，60 帧时会挑中第 6 帧（YAVG 139.8 刚好、sobel 只有 19.96）。
#   所以本脚本：抓 150 帧（约 18 s）→ 只在流尾 30 帧里按**锐度**挑 → 不够锐就重抓。
#
# ── 顺带说清 16MP 的画质（量化表实测） ────────────────────────────────
#   该相机在 16MP 档把 JPEG 质量从 Q82 降到 Q64（DC 5→11，平均量化步长 20.3→41.2），
#   每像素只有 0.56 bit（8MP 档 0.79、5MP 档 0.86）。所以"16MP 不如 5MP 清楚"是相机固件行为，
#   不是脚本问题。要"单像素更干净"，请降到 8MP 档：
#       ./grab_16MP.sh --width 3264 --height 2448 --count 80
#
# 用法：
#   ./grab_16MP.sh                                   # 4656×3496，约 40 s，锐度达标才交付
#   ./grab_16MP.sh --width 3264 --height 2448 --count 80   # 8MP 档，Q82，更干净
#   ./grab_16MP.sh --count 60                        # 快一点（约 18 s，可能没锁死）
#   ./grab_16MP.sh --min-sharp 26 --tries 3          # 锐度门槛与重试次数
#   ./grab_16MP.sh --out /tmp/a.jpg                  # 指定输出
#
# 参数：
#   --min-sharp <N>   锐度门槛（sobel 均值），默认 26
#   --tries <N>       最多重抓几次，默认 3
#   其余参数原样传给 ./grab.sh（--width / --height / --count / --window / --out …）
#
# 返回码：0 成功；2 抓拍失败；4 分辨率探测失败；7 始终没拿到图

set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
GRAB="$HERE/grab.sh"

MIN_SHARP=26
TRIES=3
PASS=""

while [ $# -gt 0 ]; do
	case "$1" in
		--min-sharp) MIN_SHARP="$2"; shift 2 ;;
		--tries)     TRIES="$2";     shift 2 ;;
		-h|--help)   sed -n '2,$p' "$0" | grep '^#' | sed 's/^# \{0,1\}//'; exit 0 ;;
		*)           PASS="$PASS $1"; shift ;;
	esac
done

sharp_of()
{
	ffmpeg -hide_banner -i "$1" \
		-vf "scale=1164:-2,format=gray,sobel,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" \
		-f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1 | cut -d= -f2
}

BEST=""
BEST_S=0
i=1
while [ "$i" -le "$TRIES" ]; do
	echo "[尝试 $i/$TRIES] 抓帧 → 尾段按锐度挑……" >&2
	OUT="$("$GRAB" --pick sharp --count 150 --window 30 $PASS 2>/dev/null | tail -1)"
	if [ -z "$OUT" ] || [ ! -f "$OUT" ]; then
		echo "[警告] 第 $i 次没拿到文件" >&2
		i=$(( i + 1 ))
		continue
	fi
	S="$(sharp_of "$OUT")"
	echo "[信息] 本张锐度 sobel=${S:-?}（门槛 $MIN_SHARP）" >&2
	if [ -z "$BEST" ] || awk "BEGIN{exit !(${S:-0} > $BEST_S)}"; then
		BEST="$OUT"
		BEST_S="${S:-0}"
	fi
	awk "BEGIN{exit !(${S:-0} >= $MIN_SHARP)}" && break
	echo "[警告] 锐度不足（对焦没锁定），重抓……" >&2
	i=$(( i + 1 ))
done

if [ -z "$BEST" ]; then
	echo "多次尝试都没拿到成片" >&2
	exit 7
fi

echo "[信息] 交付：锐度 sobel=$BEST_S" >&2
echo "$BEST"
exit 0
