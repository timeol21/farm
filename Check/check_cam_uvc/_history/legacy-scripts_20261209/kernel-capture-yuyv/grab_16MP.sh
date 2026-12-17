#!/bin/sh
# grab_16MP.sh — 方法②（YUYV 未压缩）高像素取图
#
# ── 重要事实：这台相机的 YUYV 高像素档**不稳定甚至取不到**（实测 2026-12-03） ──
#   4656×3496 YUYV（单帧 32.5 MB）：稳定失败，8.3 s 后 `select timeout`（rc=2）。
#   3264×2448 YUYV（单帧 15.9 MB）：**约一半概率能成**，每次约 10 s；失败时同样 timeout。
#   原因：相机在 YUYV 大档握手/出帧不稳定，与脚本参数无关。
#   另一个坑：该档只有约 0.3 fps，**自动曝光按帧收敛**，抓 3 帧出来是暗的（实测 YAVG 67），
#   必须抓够 20 帧（约 70 秒）曝光才正常。所以 8MP 未压缩路径默认 count=20、约 70 秒一张。
#
#   所以本脚本：先试 16MP → 不行退 8MP 并**自动重试几次** → 仍失败就明确告诉你改走方法①。
#
# ── 值得一试的理由 ────────────────────────────────────────────────────
#   方法① 的 8MP 是相机压缩过的（Q82，0.79 bit/px）；这里是相机**不压缩**的原始像素
#   + 板上 q2 编码一次，源头无损。对细小缺陷/纹理，成功的 8MP 未压缩通常比 16MP 压缩档干净。
#
# 输出：photo/<YYYYMMDD_HH>/<时间戳>_yuyv.jpg
#
# 用法：
#   ./grab_16MP.sh                 # 先试 16MP，失败退 8MP（抓 20 帧，约 70 秒），最多重试 4 次
#   ./grab_16MP.sh --res 8mp       # 跳过 16MP 试探，直接 8MP（省 8 秒）
#   ./grab_16MP.sh --tries 6       # 多试几次（每次约 10 秒）
#   ./grab_16MP.sh --out /tmp/a.jpg
#
# 参数：
#   --res 16mp|8mp    目标档位，默认 16mp（失败自动退 8mp）
#   --tries <N>       8MP 档最多试几次，默认 4
#   --count <N>       8MP 档抓多少帧，默认 20（少于 20 帧曝光会是暗的）
#   其余参数原样传给 ./grab.sh（--quality / --out / --target-luma …）
#
# 返回码：0 成功；2 大档取不到帧（建议改用方法①）；6 编码失败

set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
GRAB="$HERE/grab.sh"

RES=16mp
TRIES=4
COUNT=20
MIN_SHARP=24
PASS=""

while [ $# -gt 0 ]; do
	case "$1" in
		--res)   RES="$2";   shift 2 ;;
		--tries) TRIES="$2"; shift 2 ;;
		--count) COUNT="$2"; shift 2 ;;
		-h|--help) sed -n '2,$p' "$0" | grep '^#' | sed 's/^# \{0,1\}//'; exit 0 ;;
		*)       PASS="$PASS $1"; shift ;;
	esac
done

if [ "$RES" = "16mp" ]; then
	echo "[第一步] 试 4656×3496 YUYV（单帧 32.5 MB）……" >&2
	if "$GRAB" --width 4656 --height 3496 --count 3 --no-auto-exposure $PASS; then
		exit 0
	fi
	echo "[信息] 16MP YUYV 取不到（select timeout），退到 8MP 未压缩并重试。" >&2
fi

sharp_of()
{
	ffmpeg -hide_banner -i "$1" \
		-vf "scale=1164:-2,format=gray,sobel,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" \
		-f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1 | cut -d= -f2
}

i=1
while [ "$i" -le "$TRIES" ]; do
	echo "[8MP 第 $i/$TRIES 次] 3264×2448 未压缩，抓 ${COUNT} 帧（约 $(( COUNT * 10 / 3 )) s）……" >&2
	OUT="$("$GRAB" --width 3264 --height 2448 --count "$COUNT" $PASS 2>/dev/null | tail -1)"
	if [ -n "$OUT" ] && [ -f "$OUT" ]; then
		S="$(sharp_of "$OUT")"
		echo "[信息] 8MP 未压缩取图成功，锐度 sobel=${S:-?}（门槛 $MIN_SHARP）" >&2
		if awk "BEGIN{exit !(${S:-0} >= $MIN_SHARP)}"; then
			echo "[信息] 相机未压缩源 + 板上 q2 编码一次，可用。" >&2
			echo "$OUT"
			exit 0
		fi
		echo "[警告] 锐度不足：该档只有约 1 fps，自动对焦来不及锁定。" >&2
		echo "       图已保留：$OUT（不要用于训练集）" >&2
		echo "       这个分辨率下请改用方法①或③，它们能按锐度挑帧。" >&2
		echo "$OUT"
		exit 7
	fi
	i=$(( i + 1 ))
done

echo "" >&2
echo "本相机在 YUYV 高像素档反复取不到帧（这是相机固件行为，不是参数问题）。" >&2
echo "请改用方法①（MJPG 零转码，16MP 稳定）：" >&2
echo "    ../kernel-capture-mjpg/grab_16MP.sh" >&2
echo "或用方法③（纯 ffmpeg 常开流）：" >&2
echo "    ../ffmpeg-cli/grab_16MP.sh" >&2
exit 2
