#!/bin/sh
# focus.sh - drive autofocus on this UVC camera (V4L2 focus_auto / focus_absolute)
#
# Usage:
#   ./focus.sh status         show auto/manual and the current focus value
#   ./focus.sh auto           hand focus back to the camera
#   ./focus.sh lock           freeze the current value (whatever AF converged to)
#   ./focus.sh set 300        set a value manually (1..1023, larger is usually farther)
#   ./focus.sh scan [step]    sweep the range, one frame per step, pick the sharpest and lock
#   ./focus.sh restore        same as auto
#
# Notes:
#   - focus_absolute is a VCM motor position inside the module, NOT a distance; only scan
#     can calibrate it.
#   - scan changes focus only; exposure and resolution are untouched. It ends on the
#     sharpest step with manual focus (auto=0).
#   - For near/far switching: scan once for the near distance and once for the far one,
#     then use set to jump between them.
set -u

DEV=${DEV:-/dev/video0}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/out"
mkdir -p "$OUT"
TMP=/dev/shm

need() { command -v "$1" > /dev/null 2>&1 || { echo "missing: $1" >&2; exit 3; }; }
need v4l2-ctl
need ffmpeg

busy_check() {
	if fuser "$DEV" > /dev/null 2>&1; then
		echo "Error: $DEV is busy (a stream running?). Run ./ffmpeg-cli/grab_stream.sh stop first" >&2
		exit 3
	fi
}

curve() {   # 量中心区 sobel：对焦是否准，看目标区而不是全幅
	ffmpeg -hide_banner -i "$1" \
		-vf "crop=iw/2:ih/2,format=gray,sobel,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" \
		-f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1 | cut -d= -f2
}

shot() {     # 抓一帧 1280x720 MJPG 到 $1
	v4l2-ctl -d "$DEV" --set-fmt-video=width=1280,height=720,pixelformat=MJPG \
		--stream-mmap=2 --stream-count=1 --stream-to="$1" > /dev/null 2>&1
}

cmd=${1:-status}
case "$cmd" in
status)
	echo "Device: $DEV"
	v4l2-ctl -d "$DEV" --get-ctrl=focus_auto,focus_absolute 2>&1
	echo "(focus_auto=1 auto; focus_auto=0 manual, focus_absolute applies)"
	;;

auto|restore)
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=1
	echo "Auto focus restored."
	v4l2-ctl -d "$DEV" --get-ctrl=focus_auto,focus_absolute
	;;

lock)
	cur=$(v4l2-ctl -d "$DEV" --get-ctrl=focus_absolute 2>/dev/null | awk -F': ' '{print $2}')
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=0
	[ -n "${cur:-}" ] && v4l2-ctl -d "$DEV" --set-ctrl=focus_absolute="$cur" > /dev/null 2>&1
	echo "Locked at the current value: ${cur:-unknown} (focus_auto=0)"
	;;

set)
	v=${2:-}
	[ -n "$v" ] || { echo "Usage: ./focus.sh set <1..1023>" >&2; exit 2; }
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=0
	v4l2-ctl -d "$DEV" --set-ctrl=focus_absolute="$v"
	echo "Set manual focus_absolute=$v"
	;;

scan)
	busy_check
	step=${2:-32}
	f="$TMP/focus_scan.jpg"
	echo "Scanning focus_absolute (step $step): one frame per step, measuring center sobel..." >&2
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=0
	best_v=0; best_s=0; v=1
	: > "$OUT/focus_curve.txt"
	while [ "$v" -le 1023 ]; do
		v4l2-ctl -d "$DEV" --set-ctrl=focus_absolute="$v" > /dev/null 2>&1
		sleep 0.15
		shot "$f"
		s=$(curve "$f")
		printf '%4d  %s\n' "$v" "${s:-0}" >> "$OUT/focus_curve.txt"
		printf '  %4d -> %s\n' "$v" "${s:-?}" >&2
		if [ -n "${s:-}" ] && awk "BEGIN{exit !($s > $best_s)}"; then
			best_s=$s; best_v=$v
		fi
		v=$((v + step))
	done
	# 在最优值附近做一次 ±step/2 细扫，避免步长太粗
	fine=$((step / 2))
	if [ "$fine" -ge 1 ] && [ "$best_v" -gt "$fine" ]; then
		v=$((best_v - fine))
		while [ "$v" -le "$((best_v + fine))" ] && [ "$v" -le 1023 ]; do
			[ "$v" -lt 1 ] && v=1
			v4l2-ctl -d "$DEV" --set-ctrl=focus_absolute="$v" > /dev/null 2>&1
			sleep 0.15
			shot "$f"
			s=$(curve "$f")
			printf '%4d  %s  (fine)\n' "$v" "${s:-0}" >> "$OUT/focus_curve.txt"
			if [ -n "${s:-}" ] && awk "BEGIN{exit !($s > $best_s)}"; then
				best_s=$s; best_v=$v
			fi
			v=$((v + 1))
		done
	fi
	v4l2-ctl -d "$DEV" --set-ctrl=focus_absolute="$best_v" > /dev/null 2>&1
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=0 > /dev/null 2>&1
	echo
	echo "Best: focus_absolute=$best_v  center sobel=$best_s"
	echo "Stopped at the best value, manual (auto=0). Curve: $OUT/focus_curve.txt"
	rm -f "$f"
	;;

*)
	sed -n '2,18p' "$0" | sed 's/^# \{0,1\}//'
	;;
esac
