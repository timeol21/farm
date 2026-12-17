#!/bin/sh
# grab_stream.sh - method 1 (kernel-capture-mjpg): persistent stream, grab frames on demand
#
# Split of duties with grab_frame.sh:
#   grab_stream.sh  starts one stream and keeps it open; each photo only copies a frame
#                   (sub-second) and the focus never moves. Use for bursts / tuning loops.
#   grab_frame.sh   start -> lock focus -> grab one -> stop. Use when you need a single shot.
#
# Why a persistent stream (measured):
#   Closing the stream resets the lens motor: "set -> start -> grab -> stop" gave a sharp
#   frame only 1 time out of 4. With one open stream, focus_absolute is written once and
#   every following frame stays on that focus.
#
# Usage:
#   ./grab_stream.sh start [--size 4656x3496] [--focus N|auto] [--warm 6]
#   ./grab_stream.sh photo [--out /path/x.jpg] [--min-sharp 20]
#   ./grab_stream.sh status
#   ./grab_stream.sh stop
#
# Notes:
#   - start applies the saved value from focus_profiles.conf (via ./focus_set.sh apply).
#     Without a saved entry the camera keeps auto focus and a warning is printed.
#   - --focus N overrides the saved value for this stream only (nothing is written).
#   - Images go to ./photo/<YYYYMMDD_HH>/ with millisecond names, never overwriting.
#
# Runtime state: /dev/shm/uvc_mjpg.jpg (latest frame) .state (frames/fps) .pid (keeper pid)
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
TMP=${UVC_TMPDIR:-/dev/shm}
[ -d "$TMP" ] || TMP=/tmp
SHOT="$TMP/uvc_mjpg.jpg"
STATE="$SHOT.state"
PIDF="$TMP/uvc_mjpg.pid"
LOG="$TMP/uvc_mjpg.log"
BIN="$HERE/build/capture"

DEV=/dev/video0
SIZE=4656x3496
FOCUS=""
WARM=6
OUT=""
MINSHARP=0
NOSHARP=0
CMD=${1:-}
[ $# -gt 0 ] && shift

photo_root() {
	# 2026-12-09 起：photo 归各方法目录自己所有（方法目录自包含，整目录可搬走）
	if [ -n "${UVC_PHOTO_ROOT:-}" ]; then
		printf '%s\n' "$UVC_PHOTO_ROOT"
		return 0
	fi
	printf '%s\n' "$HERE/photo"
}

while [ $# -gt 0 ]; do
	case "$1" in
		--size)      SIZE="$2"; shift 2 ;;
		--focus)     FOCUS="$2"; shift 2 ;;
		--warm)      WARM="$2"; shift 2 ;;
		--out)       OUT="$2"; shift 2 ;;
		--min-sharp) MINSHARP="$2"; shift 2 ;;
		--no-sharp)  NOSHARP=1; shift ;;
		--dev)       DEV="$2"; shift 2 ;;
		*) echo "Unknown option: $1" >&2; exit 1 ;;
	esac
done

running() {
	[ -f "$PIDF" ] || return 1
	pid=$(cat "$PIDF" 2>/dev/null)
	[ -n "${pid:-}" ] || return 1
	kill -0 "$pid" 2>/dev/null
}

complete() {
	[ -s "$1" ] || return 1
	tail -c 16 "$1" | od -An -tx1 | tr -d ' \n' | grep -q 'ffd9'
}

frames() {
	[ -f "$STATE" ] || { echo 0; return; }
	sed -n 's/.*"frames": *\([0-9]*\).*/\1/p' "$STATE" 2>/dev/null | head -1
}

sharp() {
	ffmpeg -hide_banner -i "$1" \
		-vf "crop=iw/2:ih/2,format=gray,sobel,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" \
		-f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1 | cut -d= -f2
}

case "$CMD" in
start)
	if running; then
		echo "Already running (PID $(cat "$PIDF")). Run ./grab_stream.sh stop to restart." >&2
		exit 0
	fi
	[ -x "$BIN" ] || { echo "Capture binary not found: $BIN (run ./build.sh)" >&2; exit 2; }
	[ -f "$HERE/uvc_keep.py" ] || { echo "uvc_keep.py is missing" >&2; exit 2; }

	rm -f "$SHOT" "$STATE"
	W=${SIZE%x*}; H=${SIZE#*x}
	# trap '' HUP：SSH 断开后保持器不被 SIGHUP 杀掉（常开流的意义就在这里）
	# 注意：capture 的 -f 是"强制 MJPG"开关（不带值），分辨率必须用 -s WxH。
	# 写成 -f 4656x3496 会被 getopt 当成 -f + 一个无用位置参数，实际仍是默认 1920x1080（已实测踩过）。
	sh -c "trap '' HUP; exec python3 '$HERE/uvc_keep.py' --mode mjpeg --out '$SHOT' --state '$STATE' \
		--cmd \"'$BIN' -d '$DEV' -f -s ${W}x${H} -c 999999999 -o\"" > "$LOG" 2>&1 &
	echo $! > "$PIDF"

	i=0
	while [ "$i" -lt 100 ]; do
		complete "$SHOT" && break
		i=$((i + 1))
		sleep 0.1
	done
	if ! running; then
		echo "Failed to start the stream. Log:" >&2
		cat "$LOG" >&2
		rm -f "$PIDF"
		exit 2
	fi
	if ! complete "$SHOT"; then
		echo "[warn] no complete first frame within 10 s; recheck with ./grab_stream.sh status" >&2
	fi
	echo "[info] stream started: PID $(cat "$PIDF")  ${W}x${H} MJPG -> $SHOT"

	# 锁焦：显式 --focus 优先，否则用存档值
	if [ "${FOCUS:-}" = "auto" ]; then
		"$HERE/focus_set.sh" auto || true
	elif [ -n "${FOCUS:-}" ]; then
		"$HERE/focus_set.sh" set "$FOCUS" || true
	else
		"$HERE/focus_set.sh" apply --warm "$WARM" || true
	fi

	# 锁焦后必须等一帧"锁焦之后才写入"的新帧。
	# 否则 photo 可能立刻拷贝到保持器里"锁焦之前"留下的旧帧（实测 sobel 23 vs 42，差一倍）。
	t0=$(date +%s)
	i=0
	while [ "$i" -lt 50 ]; do
		m=$(date -r "$SHOT" +%s 2>/dev/null || echo 0)
		[ "${m:-0}" -ge "$t0" ] && break
		i=$((i + 1))
		sleep 0.1
	done
	echo "[info] focus applied, latest frame refreshed"
	;;

photo)
	if ! running; then
		echo "Stream is not running. Run ./grab_stream.sh start first" >&2
		exit 3
	fi
	TS="$(date +%Y%m%d_%H%M%S)_$(date +%N | cut -c1-3)"
	if [ -z "$OUT" ]; then
		DIR="$(photo_root)/$(date +%Y%m%d_%H)"
		mkdir -p "$DIR" || exit 2
		OUT="$DIR/${TS}_mjpg-stream.jpg"
	fi
	if [ -e "$OUT" ]; then
		n=1
		while [ -e "${OUT%.jpg}_$n.jpg" ]; do n=$((n + 1)); done
		OUT="${OUT%.jpg}_$n.jpg"
	fi
	i=0
	while [ "$i" -lt 100 ]; do
		if complete "$SHOT"; then
			if cp "$SHOT" "$OUT" 2>/dev/null && complete "$OUT"; then
				# --no-sharp：只拷贝不算锐度。scan 用它在采集阶段快速拿帧，
				# 把 sobel 计算留给后面 3 路并行，避免逐档等待 0.8 s 的解码。
				if [ "${NOSHARP:-0}" = "1" ]; then
					S=""
				else
					S=$(sharp "$OUT")
				fi
				echo "$OUT"
				if [ -n "${S:-}" ]; then echo "center sobel: $S" >&2; fi
				if [ "${NOSHARP:-0}" != "1" ] && [ "${MINSHARP:-0}" -gt 0 ] 2>/dev/null; then
					if awk "BEGIN{exit !(${S:-0} < $MINSHARP)}"; then
						echo "[below] sobel ${S:-0} < threshold $MINSHARP: focus not locked, or working distance changed." >&2
						exit 5
					fi
				fi
				exit 0
			fi
		fi
		i=$((i + 1))
		sleep 0.02
	done
	echo "No complete frame (camera unplugged? see $LOG)" >&2
	rm -f "$OUT"
	exit 2
	;;

stop)
	if ! running; then
		echo "Not running" >&2
		rm -f "$PIDF"
		exit 3
	fi
	pid=$(cat "$PIDF")
	kill "$pid" 2>/dev/null
	i=0
	while [ "$i" -lt 30 ]; do
		kill -0 "$pid" 2>/dev/null || break
		i=$((i + 1)); sleep 0.1
	done
	kill -9 "$pid" 2>/dev/null || true
	pkill -f "capture -d $DEV" 2>/dev/null || true
	rm -f "$PIDF"
	echo "Stopped (PID $pid)"
	;;

status)
	if running; then
		echo "Running: PID $(cat "$PIDF")"
		echo "Frames: $(frames)"
		[ -s "$SHOT" ] && echo "Latest frame: $(wc -c < "$SHOT") bytes  $(date -r "$SHOT" '+%H:%M:%S' 2>/dev/null)"
		complete "$SHOT" && echo "Integrity: FFD9 present (safe to copy)" || echo "Integrity: being overwritten, retry later"
		echo "Focus: $(v4l2-ctl -d "$DEV" --get-ctrl=focus_auto,focus_absolute 2>/dev/null | tr '\n' ' ')"
		exit 0
	fi
	echo "Not running"
	exit 3
	;;

*)
	sed -n '2,26p' "$0"
	exit 1
	;;
esac
