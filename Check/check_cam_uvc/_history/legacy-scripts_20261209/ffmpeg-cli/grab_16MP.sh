#!/bin/sh
# grab_16MP.sh — 方法③（纯 ffmpeg）16MP 自动对焦取图：常开流 + 锐度轮询
#
# 适用：16MP 自动对焦 UVC（如 Sonix 0c45:636d，4656×3496）。
# 做法：让相机常开流（`-c:v copy` 逐帧覆盖写 /dev/shm，零转码），
#       连续拍照并测锐度，达标才交付 —— 因为自动对焦要几秒才锁死。
#
# 为什么不能拍一张就走（2026-12-03 实测）：
#   起流 2 s 就拍，锐度 sobel 只有 18.9~20.8（对焦没锁）；
#   预热 ≥4 s 后稳定在 27.8（与 2MP 定焦相机的 27.3 同级）。
#   所以本脚本轮询，不靠固定等待时间猜。
#
# 速度：第一次要预热（约 6~9 s），之后每张 **约 1 s**（含 0.9 s 测锐度；纯拷贝 40~75 ms）。
#       常开流会**独占相机**，用完 `--stop`。
#
# 输出：photo/<YYYYMMDD_HH>/<时间戳>_ffmpeg-stream.jpg
#
# 用法：
#   ./grab_16MP.sh                  # 拍一张（自动预热 + 轮询到达标）
#   ./grab_16MP.sh --min-sharp 0    # 不校验，直接拍（约 0.1 s，可能拍到软片）
#   ./grab_16MP.sh --min-sharp 28   # 更严格
#   ./grab_16MP.sh --stop           # 停常开流，释放相机
#   ./grab_16MP.sh --status         # 看常开流状态
#   ./grab_16MP.sh --out /tmp/a.jpg
#
# 参数：
#   --min-sharp <N>   锐度门槛（sobel 均值），默认 26；0 = 不校验
#   --tries <N>       最多轮询几次（间隔 2 s），默认 12
#   --wait <N>        首次起流的预热秒数，默认 2（之后靠轮询兜底）
#   --stop / --status 控制常开流

set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
STREAM="$HERE/stream.sh"

MIN_SHARP=26
TRIES=12
WAIT=2
OUT=""
ACTION="shoot"

while [ $# -gt 0 ]; do
	case "$1" in
		--min-sharp) MIN_SHARP="$2"; shift 2 ;;
		--tries)     TRIES="$2";     shift 2 ;;
		--wait)      WAIT="$2";      shift 2 ;;
		--out)       OUT="$2";       shift 2 ;;
		--stop)      ACTION="stop";   shift ;;
		--status)    ACTION="status"; shift ;;
		-h|--help)   sed -n '2,$p' "$0" | grep '^#' | sed 's/^# \{0,1\}//'; exit 0 ;;
		*)           echo "未知参数：$1（用 --help 看说明）" >&2; exit 1 ;;
	esac
done

[ -x "$STREAM" ] || { echo "找不到 stream.sh：$STREAM" >&2; exit 2; }

case "$ACTION" in
	stop)   exec "$STREAM" stop ;;
	status) exec "$STREAM" status ;;
esac

running()
{
	"$STREAM" status >/dev/null 2>&1
}

sharp_of()
{
	ffmpeg -hide_banner -i "$1" \
		-vf "scale=1164:-2,format=gray,sobel,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" \
		-f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1 | cut -d= -f2
}

if ! running; then
	echo "[信息] 启动常开流（预热 ${WAIT}s）……" >&2
	"$STREAM" start --wait "$WAIT" >/dev/null 2>&1 || { echo "常开流启动失败" >&2; exit 2; }
fi

BEST=""
BEST_S=0
CREATED=""
i=1
while [ "$i" -le "$TRIES" ]; do
	if [ -n "$OUT" ] && [ "$i" -eq "$TRIES" ]; then
		SHOT="$("$STREAM" photo --out "$OUT" 2>/dev/null | tail -1)"
	else
		SHOT="$("$STREAM" photo 2>/dev/null | tail -1)"
	fi
	if [ -n "$SHOT" ] && [ -f "$SHOT" ]; then
		S="$(sharp_of "$SHOT")"
		echo "[轮询 $i/$TRIES] 锐度 sobel=${S:-?}（门槛 $MIN_SHARP）" >&2
		if [ -z "$BEST" ] || awk "BEGIN{exit !(${S:-0} > $BEST_S)}"; then
			BEST="$SHOT"
			BEST_S="${S:-0}"
		fi
		CREATED="$CREATED $SHOT"
		awk "BEGIN{exit !(${S:-0} >= $MIN_SHARP)}" && break
	fi
	i=$(( i + 1 ))
	[ "$i" -le "$TRIES" ] && sleep 2
done

if [ -z "$BEST" ]; then
	echo "常开流没有产出可用的帧" >&2
	exit 7
fi

# 只保留最终那张；本次轮询产生的其余图删掉（不碰目录里以前的照片）
if [ -n "$OUT" ] && [ -f "$OUT" ] && [ "$BEST" != "$OUT" ]; then
	cp -f "$BEST" "$OUT"
	rm -f "$BEST"
	BEST="$OUT"
fi
for f in $CREATED; do
	[ "$f" != "$BEST" ] && [ -f "$f" ] && rm -f "$f"
done

echo "[信息] 交付：锐度 sobel=$BEST_S" >&2
echo "[提示] 常开流仍在后台，下次拍照约 1 s；用完执行 ./grab_16MP.sh --stop" >&2
echo "$BEST"
exit 0
