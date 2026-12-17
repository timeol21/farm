#!/bin/sh
# focus_set.sh - manual focus control (one identical copy per method directory)
#
# Why: focus is a VCM motor position (focus_absolute 1..1023), not a distance in cm.
#      Workflow: try a value -> shoot -> look at it -> save it. Afterwards
#      grab_stream.sh / grab_frame.sh apply the saved value automatically.
#
# Commands:
#   ./focus_set.sh status              device, camera id, current value, saved value, stream state
#   ./focus_set.sh set N               move the motor to N (needs an open stream to stick)
#   ./focus_set.sh auto                hand focus back to the camera
#   ./focus_set.sh scan [lo] [hi] [step] [settle_s]
#                                      sweep a range and print the sobel table.
#                                      With a stream open it sweeps THAT stream (16MP, recommended):
#                                      frames are captured serially (one lens motor) and scored in
#                                      parallel with SCAN_WORKERS workers (default 3 of 4 cores);
#                                      with no stream it falls back to a 720p short-stream probe.
#   ./focus_set.sh save [note]         store the current value in focus_profiles.conf (per camera)
#   ./focus_set.sh apply [--warm N]    lock to the saved value (called by the grab scripts)
#   ./focus_set.sh show                print the profile table
#
# Recommended flow:
#   1) ./focus_set.sh scan 300 600 16     find the step with the highest center sobel
#   2) ./focus_set.sh set 409             move to that value
#   3) ./grab_frame.sh                    shoot one frame and inspect it
#   4) ./focus_set.sh save thread-closeup save it, later shots reuse it
#
# Notes (measured, do not "fix"):
#   - Closing the stream resets the motor: set -> start -> shoot -> stop produced a sharp
#     frame only 1 time out of 4. Set the value while a stream is open.
#   - With focus_auto=1, focus_absolute reads back as 1, so scanning is the only way.
set -u

DEV=${DEV:-/dev/video0}
HERE=$(cd "$(dirname "$0")" && pwd)
PROF=${FOCUS_PROF:-$HERE/focus_profiles.conf}
OUT="$HERE/focus_out"
TMP=${UVC_TMPDIR:-/dev/shm}
[ -d "$TMP" ] || TMP=/tmp
F="$TMP/focus_set_probe.jpg"

mkdir -p "$OUT"

need() { command -v "$1" > /dev/null 2>&1 || { echo "Missing command: $1" >&2; exit 3; }; }
need v4l2-ctl
need ffmpeg

cam_serial() { v4l2-ctl -d "$DEV" --all 2>/dev/null | awk -F': *' '/Serial *:/{print $2; exit}'; }
cam_bus()    { v4l2-ctl -d "$DEV" --all 2>/dev/null | awk -F': *' '/Bus info *:/{print $2; exit}'; }
cam_key() {
	s=$(cam_serial); b=$(cam_bus)
	[ -n "${s:-}" ] || s=noserial
	[ -n "${b:-}" ] || b=nobus
	printf '%s@%s' "$s" "$b"
}

lookup() {
	[ -f "$PROF" ] || return 1
	awk -v k="$1" '$1==k && $0 !~ /^#/ {print $2; exit}' "$PROF"
}

refval() {
	[ -f "$PROF" ] || return 1
	awk -v k="$1" '$1==k && NF>=3 {print $3; exit}' "$PROF"
}

busy() {
	for fd in /proc/[0-9]*/fd/*; do
		[ -e "$fd" ] 2>/dev/null || continue
		[ "$(readlink "$fd" 2>/dev/null)" = "$DEV" ] && return 0
	done
	return 1
}

cur_val() { v4l2-ctl -d "$DEV" --get-ctrl=focus_absolute 2>/dev/null | awk -F': *' '{print $2}'; }
cur_auto() { v4l2-ctl -d "$DEV" --get-ctrl=focus_auto 2>/dev/null | awk -F': *' '{print $2}'; }

curve() {
	ffmpeg -hide_banner -i "$1" \
		-vf "crop=iw/2:ih/2,format=gray,sobel,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" \
		-f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1 | cut -d= -f2
}

probe() {
	# 三个防坑（都是实测出来的）：
	#  1) 每档都必须重新关掉自动对焦：部分 UVC 相机在流关闭后会自己把 focus_auto 恢复成 1，
	#     此时写 focus_absolute 会被固件忽略，扫出来一片差不多的数字（假曲线）。
	#  2) 先删旧文件：短流若失败，$F 还是上一档的图，会把上一档的锐度当成这一档（假平台）。
	#  3) 设完等 0.6s：马达移动需要时间，立刻取帧拿到的是移动前的画面。
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=0 > /dev/null 2>&1
	v4l2-ctl -d "$DEV" --set-ctrl=focus_absolute="$1" > /dev/null 2>&1
	sleep 0.6
	rm -f "$F"
	v4l2-ctl -d "$DEV" --set-fmt-video=width=1280,height=720,pixelformat=MJPG \
		--stream-mmap=2 --stream-count=5 --stream-to="$F" > /dev/null 2>&1
	[ -s "$F" ] || { echo ""; return; }
	curve "$F"
}

cmd=${1:-status}
# 无参数时 $#=0，POSIX 规定 shift 是特殊内建，失败会让 shell 直接退出（rc=2 且无输出）。
# 所以必须先判 $#，不能靠 "|| true" 兜底。
[ "$#" -gt 0 ] && shift

case "$cmd" in
status)
	echo "Device    : $DEV"
	echo "Camera ID : $(cam_key)"
	echo "Profile   : $PROF"
	echo "Current   : focus_auto=$(cur_auto)  focus_absolute=$(cur_val)"
	v=$(lookup "$(cam_key)" || true)
	if [ -n "${v:-}" ]; then
		echo "Saved     : focus_absolute=$v"
	else
		echo "Saved     : none (run scan, then set + save)"
	fi
	if busy; then echo "Busy      : yes, a stream is running (ok for set/apply)"; else echo "Busy      : no (set only applies to a running stream)"; fi
	;;

set)
	v=${1:-}
	[ -n "${v:-}" ] || { echo "Usage: $0 set <1..1023>" >&2; exit 2; }
	case "$v" in *[!0-9]*) echo "Value must be a number 1..1023" >&2; exit 2 ;; esac
	[ "$v" -ge 1 ] && [ "$v" -le 1023 ] || { echo "Out of range 1..1023" >&2; exit 2; }
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=0 > /dev/null 2>&1
	sleep 0.2
	v4l2-ctl -d "$DEV" --set-ctrl=focus_absolute="$v" > /dev/null 2>&1
	sleep 0.2
	now=$(cur_val)
	echo "Set: focus_auto=0  focus_absolute=$v (read back ${now:-?})"
	if [ "${now:-x}" != "$v" ]; then
		echo "Warning: read-back differs. Without an open stream the firmware may delay it; start a stream first." >&2
	fi
	if ! busy; then
		echo "Note: no stream is open. To shoot with this value run ./grab_stream.sh start (it applies the saved value)." >&2
		echo "      Or run ./focus_set.sh save to store the current value." >&2
	fi
	;;

auto)
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=1 > /dev/null 2>&1
	echo "Auto focus restored; convergence takes about 4-7 s"
	;;

scan)
	lo=${1:-300}; hi=${2:-700}; step=${3:-16}; settle=${4:-1}
	case "$lo$hi$step$settle" in *[!0-9]*) echo "Usage: scan [lo] [hi] [step] [settle_s]" >&2; exit 2 ;; esac
	printf '# value  sharpness\n' > "$OUT/scan_manual.txt"
	best_v=0; best_s=0
	if busy; then
		# 流内扫描（16MP 推荐路径）：不重起流，AE 已收敛，每档只等马达移动 + 一帧输出。
		# 旧版是每档起 5 帧 720p 短流，起流瞬间 AE 未收敛，实测会把峰值判到左边界。
		GS="$HERE/grab_stream.sh"
		if [ ! -x "$GS" ]; then
			echo "Error: $HERE/grab_stream.sh not found; cannot sweep inside the running stream." >&2
			exit 3
		fi
		# 两阶段：采集必须串行（马达是单设备，一次只能停在一个位置），
		# 计算（解码 + sobel，16MP 约 0.8 s/帧）按 SCAN_WORKERS 路并行，默认 3 核。
		WORK=${SCAN_WORKERS:-3}
		JOBS="$TMP/focus_scan_jobs"
		rm -rf "$JOBS"; mkdir -p "$JOBS"
		steps=$(( (hi - lo) / step + 1 ))
		echo "In-stream sweep $lo..$hi step $step (settle ${settle}s/step, ${WORK} workers, this stream is reused)..." >&2
		v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=0 > /dev/null 2>&1
		v=$lo; n=0
		while [ "$v" -le "$hi" ]; do
			v4l2-ctl -d "$DEV" --set-ctrl=focus_absolute="$v" > /dev/null 2>&1
			sleep "$settle"
			n=$((n + 1))
			# 进度只占一行（终端用 \r 覆写），不要每档一行，否则最终曲线被挤出屏幕。
			if [ -t 2 ]; then
				printf '\r  capturing %d/%d (%s)' "$n" "$steps" "$v" >&2
			else
				printf '  capturing %d/%d (%s)\n' "$n" "$steps" "$v" >&2
			fi
			if "$GS" photo --no-sharp --out "$JOBS/$v.jpg" > /dev/null 2>&1; then
				:
			else
				rm -f "$JOBS/$v.jpg"
				printf '\r  capturing %d/%d (%s) FAILED\n' "$n" "$steps" "$v" >&2
			fi
			v=$((v + step))
		done
		if [ -t 2 ]; then printf '\r%*s\r' 40 '' >&2; fi
		total=$(ls "$JOBS"/*.jpg 2>/dev/null | wc -l)
		echo "Computing $total frames with ${WORK} workers..." >&2
		ls "$JOBS"/*.jpg 2>/dev/null | xargs -P "$WORK" -n 1 sh -c '
			v=$(basename "$1" .jpg)
			s=$(ffmpeg -hide_banner -threads 1 -i "$1" \
				-vf "crop=iw/2:ih/2,format=gray,sobel,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" \
				-f null - 2>/dev/null | grep -o "YAVG=[0-9.]*" | head -1 | cut -d= -f2)
			printf "%s %s\n" "$v" "${s:-0}"
		' _ > "$JOBS/res.txt"
		sort -n "$JOBS/res.txt" | while read -r vv ss; do
			printf '%6s  %s\n' "$vv" "$ss"
			printf '%6s  %s\n' "$vv" "$ss" >> "$OUT/scan_manual.txt"
		done
		bm=$(awk 'BEGIN{bs=-1} NF>=2 {if ($2+0 > bs) {bs=$2+0; bv=$1+0}} END{if (bs<0) print "0 0"; else print bv+0" "bs+0}' "$JOBS/res.txt")
		best_v=${bm%% *}; best_s=${bm##* }
		rm -rf "$JOBS"
	else
		echo "No stream open -> falling back to the 720p short-stream probe." >&2
		echo "For 16MP numbers start a stream first: ./grab_stream.sh start --size 4656x3496" >&2
		echo "Scanning $lo..$hi step $step; 5-frame probe per step, measuring center sobel..." >&2
		v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=0 > /dev/null 2>&1
		v=$lo
		while [ "$v" -le "$hi" ]; do
			s=$(probe "$v")
			[ -n "${s:-}" ] || s=0
			printf '%6d  %s\n' "$v" "$s"
			printf '%6d  %s\n' "$v" "$s" >> "$OUT/scan_manual.txt"
			if awk "BEGIN{exit !($s > $best_s)}"; then best_s=$s; best_v=$v; fi
			v=$((v + step))
		done
	fi
	echo
	echo "Best: focus_absolute=$best_v  sobel=$best_s"
	echo "Curve: $OUT/scan_manual.txt"
	echo "Next: $0 set $best_v then ./grab_frame.sh to inspect, then $0 save if good"
	;;

save)
	note=${1:-}
	v=$(cur_val)
	auto=$(cur_auto)
	[ -n "${v:-}" ] || { echo "Cannot read focus_absolute" >&2; exit 3; }
	if [ "$auto" = "1" ]; then
		echo "Warning: focus_auto=1 (auto). A saved value would be meaningless; set a fixed value first." >&2
		exit 4
	fi
	if busy; then
		ref="-"
	else
		ref=$(probe "$v")
		[ -n "${ref:-}" ] || ref="-"
	fi
	key=$(cam_key)
	[ -n "${note:-}" ] || note="manual $(date '+%Y-%m-%d %H:%M')"
	if [ -f "$PROF" ]; then
		awk -v k="$key" '$1!=k' "$PROF" > "$PROF.tmp" && mv "$PROF.tmp" "$PROF"
	else
		printf '# camera-id                              focus   ref-sobel  note\n' > "$PROF"
	fi
	printf '%-36s %6s %9s  %s\n' "$key" "$v" "${ref:--}" "$note" >> "$PROF"
	echo "Saved: $key -> focus_absolute=$v (ref sobel ${ref:--})"
	echo "Profile: $PROF"
	;;

apply)
	warm=6
	while [ $# -gt 0 ]; do
		case "$1" in --warm) warm=${2:-6}; shift 2 ;; *) shift ;; esac
	done
	key=$(cam_key)
	val=$(lookup "$key" || true)
	if [ -z "${val:-}" ]; then
		echo "No saved entry for $key: camera stays on auto focus. Run set + save to lock focus." >&2
		exit 4
	fi
	if busy && [ "${warm:-0}" -gt 0 ] 2>/dev/null; then
		echo "Stream is running: let AF search for ${warm}s, then stop AF and write the position..." >&2
		v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=1 > /dev/null 2>&1
		sleep "$warm"
	fi
	v4l2-ctl -d "$DEV" --set-ctrl=focus_auto=0 > /dev/null 2>&1
	sleep 0.4
	v4l2-ctl -d "$DEV" --set-ctrl=focus_absolute="$val" > /dev/null 2>&1
	sleep 0.3
	now=$(cur_val)
	echo "Locked: focus_auto=0  focus_absolute=$val (read back ${now:-?}) id=$key"
	;;

show)
	echo "Profile: $PROF"
	[ -f "$PROF" ] && cat "$PROF" || echo "(no saved entries yet)"
	echo
	echo "Camera ID: $(cam_key)"
	;;

*)
	sed -n '2,27p' "$0"
	exit 2
	;;
esac
