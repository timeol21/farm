#!/bin/sh
# grab_stream.sh - method 2 (kernel-capture-yuyv): persistent stream, grab frames on demand
#
# Split of duties with grab_frame.sh:
#   grab_stream.sh  one long-lived stream; each photo copies a frame, focus unchanged.
#   grab_frame.sh   start -> lock focus -> grab one -> stop.
#
# Limits of this method (measured, do not expect otherwise):
#   1920x1080 is stable; 4656x3496 never delivers a first frame within capture.c's 8 s
#   timeout and ends in "select timeout". Default is therefore 1080p; use method 1 for 16MP.
#
# Difference from MJPG:
#   YUYV is uncompressed (2 bytes per pixel). The stream keeps the latest raw frame in
#   /dev/shm and photo encodes it to JPEG once (about 0.2-0.4 s more than method 1).
#
# Usage:
#   ./grab_stream.sh start [--size 1920x1080] [--focus N|auto] [--warm 6]
#   ./grab_stream.sh photo [--out /path/x.jpg] [--min-sharp X]
#   ./grab_stream.sh status
#   ./grab_stream.sh stop
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
TMP=${UVC_TMPDIR:-/dev/shm}
[ -d "$TMP" ] || TMP=/tmp
RAW="$TMP/uvc_yuyv.raw"
STATE="$RAW.state"
PIDF="$TMP/uvc_yuyv.pid"
LOG="$TMP/uvc_yuyv.log"
BIN="$HERE/build/capture"

DEV=/dev/video0
SIZE=1920x1080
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
	rm -f "$RAW" "$STATE"
	W=${SIZE%x*}; H=${SIZE#*x}
	# 方法②的 capture 里 -f 强制 YUYV，分辨率用 -s
	sh -c "trap '' HUP; exec python3 '$HERE/uvc_keep.py' --mode yuyv --width $W --height $H \
		--out '$RAW' --state '$STATE' \
		--cmd \"'$BIN' -d '$DEV' -f -s ${W}x${H} -c 999999999 -o\"" > "$LOG" 2>&1 &
	echo $! > "$PIDF"

	i=0
	while [ "$i" -lt 150 ]; do
		[ -s "$RAW" ] && [ "$(wc -c < "$RAW")" -ge $((W * H * 2)) ] && break
		i=$((i + 1)); sleep 0.1
	done
	if ! running; then
		echo "Failed to start the stream. Log:" >&2
		cat "$LOG" >&2
		rm -f "$PIDF"
		exit 2
	fi
	echo "[info] stream started: PID $(cat "$PIDF")  ${W}x${H} YUYV (raw frame $((W * H * 2)) bytes) -> $RAW"

	if [ "${FOCUS:-}" = "auto" ]; then
		"$HERE/focus_set.sh" auto || true
	elif [ -n "${FOCUS:-}" ]; then
		"$HERE/focus_set.sh" set "$FOCUS" || true
	else
		"$HERE/focus_set.sh" apply --warm "$WARM" || true
	fi

	# 锁焦后等一帧新帧，避免 photo 拿到锁焦前的旧帧（同方法①的坑）
	t0=$(date +%s)
	i=0
	while [ "$i" -lt 50 ]; do
		m=$(date -r "$RAW" +%s 2>/dev/null || echo 0)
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
	W=${SIZE%x*}; H=${SIZE#*x}
	NEED=$((W * H * 2))
	TS="$(date +%Y%m%d_%H%M%S)_$(date +%N | cut -c1-3)"
	if [ -z "$OUT" ]; then
		DIR="$(photo_root)/$(date +%Y%m%d_%H)"
		mkdir -p "$DIR" || exit 2
		OUT="$DIR/${TS}_yuyv-stream.jpg"
	fi
	if [ -e "$OUT" ]; then
		n=1
		while [ -e "${OUT%.jpg}_$n.jpg" ]; do n=$((n + 1)); done
		OUT="${OUT%.jpg}_$n.jpg"
	fi
	i=0
	while [ "$i" -lt 100 ]; do
		if [ -s "$RAW" ] && [ "$(wc -c < "$RAW")" -ge "$NEED" ]; then
			cp "$RAW" "$TMP/uvc_yuyv_snap.raw" 2>/dev/null || { i=$((i + 1)); sleep 0.02; continue; }
			if ffmpeg -hide_banner -loglevel error -y \
				-f rawvideo -pix_fmt yuyv422 -s "${W}x${H}" -i "$TMP/uvc_yuyv_snap.raw" \
				-frames:v 1 -q:v 2 "$OUT" 2>/dev/null; then
				rm -f "$TMP/uvc_yuyv_snap.raw"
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
						echo "[below] sobel ${S:-0} < threshold $MINSHARP" >&2
						exit 5
					fi
				fi
				exit 0
			fi
			rm -f "$TMP/uvc_yuyv_snap.raw"
		fi
		i=$((i + 1)); sleep 0.05
	done
	echo "No complete raw frame (camera unplugged? see $LOG)" >&2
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
	rm -f "$PIDF" "$RAW"
	echo "Stopped (PID $pid)"
	;;

status)
	if running; then
		echo "Running: PID $(cat "$PIDF")"
		echo "Frames: $(frames)"
		[ -s "$RAW" ] && echo "Latest raw frame: $(wc -c < "$RAW") bytes  $(date -r "$RAW" '+%H:%M:%S' 2>/dev/null)"
		echo "Focus: $(v4l2-ctl -d "$DEV" --get-ctrl=focus_auto,focus_absolute 2>/dev/null | tr '\n' ' ')"
		exit 0
	fi
	echo "Not running"
	exit 3
	;;

*)
	sed -n '2,20p' "$0"
	exit 1
	;;
esac
