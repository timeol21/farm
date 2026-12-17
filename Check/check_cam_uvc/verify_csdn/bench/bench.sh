#!/bin/sh
# bench.sh — 对同一目标、同一机位，分别用两种方法拍 16MP 与 8MP，
#            记录 耗时 / 体积 / CPU / 峰值内存，并把全图与 1:1 裁切都留在 photo 目录。
#
# 用法： ./bench.sh
#
# 说明：
#   1. CPU% 与峰值 RSS 由 GNU time -v 采集，**包含子进程**（capture / ffmpeg）。
#   2. 常开流（ffmpeg stream）的 CPU/RSS 是稳态值（起流后另测），不是拍照瞬间值。
#   3. 裁切坐标固定，16MP 与 8MP 取同一物理视场。
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
CAM=$(cd "$HERE/../../" && pwd)          # check_cam_uvc
OUT="$HERE/out"
mkdir -p "$OUT"
S="$OUT/bench.txt"
: > "$S"

[ -x "$HERE/sample.sh" ] || { echo "sample.sh missing" >&2; exit 3; }

if fuser /dev/video0 > /dev/null 2>&1; then
	echo "Error: /dev/video0 is busy. Run ./ffmpeg-cli/grab_stream.sh stop first" >&2
	exit 3
fi

say() { printf '%s\n' "$1" | tee -a "$S"; }
hr()  { say "------------------------------------------------------------"; }

# run_case <标签> <标签简写> <命令...>
run_case()
{
	label=$1; tag=$2; shift 2
	line=$("$HERE/sample.sh" "$OUT/$tag.out" "$@")
	wall_ms=$(echo "$line" | sed -n 's/.*wall_ms=\([0-9]*\).*/\1/p')
	cpu=$(echo "$line" | sed -n 's/.*cpu_pct=\([0-9.]*\).*/\1/p')
	rss=$(echo "$line" | sed -n 's/.*peak_rss_kb=\([0-9]*\).*/\1/p')
	rc=$(echo "$line" | sed -n 's/.*rc=\([0-9]*\).*/\1/p')

	path=$(tail -1 "$OUT/$tag.out" | tr -d '\r')
	[ -f "$path" ] || path=""

	if [ -n "$path" ] && [ -f "$path" ]; then
		sz=$(wc -c < "$path")
		wh=$(ffprobe -v error -select_streams v:0 -show_entries stream=width,height -of csv=p=0 "$path" 2>/dev/null | tr ',' 'x')
		bpp=$(awk -v s="$sz" -v w="${wh%,*}" -v h="${wh#*,}" 'BEGIN{printf "%.2f", s*8/(w*h)}')
		y=$(ffmpeg -hide_banner -i "$path" -vf "scale=320:-2,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" -f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1 | cut -d= -f2)
		so=$(ffmpeg -hide_banner -i "$path" -vf "scale=1164:-2,format=gray,sobel,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" -f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1 | cut -d= -f2)
		dir=$(dirname "$path"); base=$(basename "$path" .jpg)
		case "$wh" in
		4656x3496) cw=900; ch=900; cx=2100; cy=1250 ;;
		3264x2448) cw=630; ch=630; cx=1472; cy=876  ;;
		*)         cw=0 ;;
		esac
		if [ "$cw" -gt 0 ]; then
			ffmpeg -hide_banner -loglevel error -y -i "$path" -vf "crop=${cw}:${ch}:${cx}:${cy}" -q:v 2 "$dir/${base}_crop.jpg" 2>/dev/null
		fi
		say "$label"
		say "  output    : $path"
		say "  crop      : ${dir}/${base}_crop.jpg"
		say "  size      : ${wh:-?}"
		say "  bytes     : $((sz/1024)) KB  (${bpp} bit/px)"
		say "  luma/sharp: YAVG=${y:-?}  sobel=${so:-?}"
		say "  end-to-end: ${wall_ms} ms"
		say "  CPU       : ${cpu} % (whole process tree, one core = 100%)"
		say "  peak RSS  : ${rss} KB"
		say "  rc        : ${rc}"
	else
		say "$label"
		say "  failed: rc=${rc}, see $OUT/$tag.out"
	fi
	hr
}

say "Setup: camera at its current position, shooting two internal-thread holes on one metal part"
say "Captured: $(date '+%Y-%m-%d %H:%M:%S')"
hr

# ---------- 方法① 内核官方 capture.c（零转码） ----------
run_case "(1) kernel-capture-mjpg - 16MP (4656x3496, pick sharpest from last 150 frames)" "m16" \
	"$CAM/kernel-capture-mjpg/grab_16MP.sh"

run_case "(1) kernel-capture-mjpg - 8MP (3264x2448, pick sharpest from last 60 frames)" "m8" \
	"$CAM/kernel-capture-mjpg/grab.sh" --width 3264 --height 2448 --count 60 --pick sharp --window 25

# ---------- 方法③ ffmpeg 一次性（零转码，取末帧） ----------
run_case "(3) ffmpeg-cli - 16MP one-shot (-c:v copy, 3 s then last frame)" "f16" \
	"$CAM/ffmpeg-cli/grab_once.sh" --width 4656 --height 3496 --seconds 3

run_case "(3) ffmpeg-cli - 8MP one-shot (-c:v copy, 3 s then last frame)" "f8" \
	"$CAM/ffmpeg-cli/grab_once.sh" --width 3264 --height 2448 --seconds 3

# ---------- 方法③ 常开流（起流一次，之后每张很快） ----------
say "(3) ffmpeg-cli - persistent stream (16MP)"
"$CAM/ffmpeg-cli/stream.sh" stop > /dev/null 2>&1
t0=$(date +%s%N)
"$CAM/ffmpeg-cli/stream.sh" start --wait 4 > "$OUT/fs16_start.txt" 2>&1
t1=$(date +%s%N)
say "  start+warmup: $(( (t1 - t0) / 1000000 )) ms"
FFPID=$(pgrep -f 'ffmpeg.*v4l2' | head -1)
if [ -n "${FFPID:-}" ]; then
	sleep 2
	ps -p "$FFPID" -o pcpu=,rss= | awk '{printf "  steady state: CPU %s %%  RSS %d KB\n", $1, $2}' | tee -a "$S"
fi
run_case "(3) ffmpeg-cli - persistent stream, 16MP shot (copy + integrity check only)" "s16" \
	"$CAM/ffmpeg-cli/stream.sh" photo
"$CAM/ffmpeg-cli/stream.sh" stop > /dev/null 2>&1

say "(3) ffmpeg-cli - persistent stream (8MP)"
t0=$(date +%s%N)
"$CAM/ffmpeg-cli/stream.sh" start --width 3264 --height 2448 --wait 4 > "$OUT/fs8_start.txt" 2>&1
t1=$(date +%s%N)
say "  start+warmup: $(( (t1 - t0) / 1000000 )) ms"
FFPID=$(pgrep -f 'ffmpeg.*v4l2' | head -1)
if [ -n "${FFPID:-}" ]; then
	sleep 2
	ps -p "$FFPID" -o pcpu=,rss= | awk '{printf "  steady state: CPU %s %%  RSS %d KB\n", $1, $2}' | tee -a "$S"
fi
run_case "(3) ffmpeg-cli - persistent stream, 8MP shot" "s8" \
	"$CAM/ffmpeg-cli/stream.sh" photo
"$CAM/ffmpeg-cli/stream.sh" stop > /dev/null 2>&1

say "Done. Full and cropped images are in each method photo dir; details in $S"
