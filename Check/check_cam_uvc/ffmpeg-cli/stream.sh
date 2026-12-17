#!/bin/sh
# stream.sh - method 3 engine: ffmpeg persistent stream, each photo is one memory copy
#
# Purpose: bursts and low latency. The camera stays open and ffmpeg keeps overwriting one
#          file with the latest frame (-c:v copy). A photo copies that file and never
#          touches the camera (about 4-6 ms). Cost: /dev/video0 stays busy, so the other
#          methods cannot run at the same time.
#
# Why it is written this way (all measured):
#   1. -update 1 overwrites the same file, so there is a half-frame window: a copy may hit
#      a partially written JPEG. After each photo the last 16 bytes are checked for FFD9
#      and retried after 20 ms (checking only the final 2 bytes is not enough: JPEG allows
#      0-7 filler bytes at the tail).
#   2. -c:v copy: the camera already emits JPEG, so bytes are moved without re-encoding.
#   3. First frames and AE: the first 20+ frames are too bright, so start waits 3 s by
#      default before returning.
#
# Usage:
#   ./stream.sh start [--dev /dev/video0] [--width auto] [--height auto] [--wait 3]
#   ./stream.sh status
#   ./stream.sh photo [--out /path/x.jpg]
#   ./stream.sh stop
#
# Output path (photo):
#   1) --out given  -> use it
#   2) UVC_PHOTO_ROOT set -> $UVC_PHOTO_ROOT/<YYYYMMDD_HH>/
#   3) otherwise    -> ./photo/<YYYYMMDD_HH>/

set -u

HERE="$(cd "$(dirname "$0")" && pwd)"

TMP="${UVC_TMPDIR:-/dev/shm}"
[ -d "$TMP" ] || TMP=/tmp
SHOT="$TMP/uvc_stream.jpg"
PIDF="$TMP/uvc_stream.pid"
LOG="$TMP/uvc_stream.log"

DEV=/dev/video0
W=auto
H=auto
WAIT=3
OUT=""
CMD="${1:-}"
[ $# -gt 0 ] && shift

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
		--dev)    DEV="$2";  shift 2 ;;
		--width)  W="$2";    shift 2 ;;
		--height) H="$2";    shift 2 ;;
		--wait)   WAIT="$2"; shift 2 ;;
		--out)    OUT="$2";  shift 2 ;;
		*) echo "Unknown option: $1" >&2; exit 1 ;;
	esac
done

running()
{
	[ -f "$PIDF" ] || return 1
	pid="$(cat "$PIDF" 2>/dev/null)"
	[ -n "${pid:-}" ] || return 1
	kill -0 "$pid" 2>/dev/null
}

# 尾部 16 字节里找 FFD9：-update 1 有半帧覆盖窗口，只判最后 2 字节会误判
complete()
{
	[ -s "$1" ] || return 1
	tail -c 16 "$1" | od -An -tx1 | tr -d ' \n' | grep -q 'ffd9'
}

case "$CMD" in
start)
	if running; then
		echo "Already running (PID $(cat "$PIDF")). Run ./stream.sh stop to restart." >&2
		exit 0
	fi

	if [ "$W" = "auto" ] || [ "$H" = "auto" ]; then
		# 档位探测：ffmpeg 自带的 v4l2 枚举，不依赖任何自写工具
		RES="$(ffmpeg -hide_banner -f v4l2 -list_formats all -i "$DEV" 2>&1 | awk -v tag=mjpeg '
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
		if [ -z "$RES" ]; then
			echo "Cannot auto-detect resolution. List formats manually: ffmpeg -f v4l2 -list_formats all -i $DEV" >&2
			echo "      or pass --width/--height explicitly" >&2
			exit 4
		fi
		W="${RES%x*}"
		H="${RES#*x}"
	fi

	rm -f "$SHOT"
	ffmpeg -hide_banner -loglevel error -nostdin \
		-f v4l2 -input_format mjpeg -video_size "${W}x${H}" -i "$DEV" \
		-c:v copy -f image2 -update 1 "$SHOT" > "$LOG" 2>&1 &
	echo $! > "$PIDF"
	echo "[info] stream started: PID $(cat "$PIDF"), ${W}x${H} MJPG -> $SHOT" >&2

	# 等首帧出现（最多 5 秒）
	i=0
	while [ "$i" -lt 50 ]; do
		complete "$SHOT" && break
		i=$(( i + 1 ))
		sleep 0.1
	done
	if ! running; then
		echo "Failed to start the stream. ffmpeg output:" >&2
		cat "$LOG" >&2
		rm -f "$PIDF"
		exit 2
	fi
	if ! complete "$SHOT"; then
		echo "[warn] no complete first frame within 5 s; continuing, check with ./stream.sh status" >&2
	fi

	# AE 收敛：实测起流后 20+ 帧才稳定，这里按秒等
	if [ "${WAIT:-0}" -gt 0 ] 2>/dev/null; then
		echo "[info] waiting ${WAIT}s for auto exposure to settle..." >&2
		sleep "$WAIT"
	fi
	exit 0
	;;

stop)
	if ! running; then
		echo "Not running" >&2
		rm -f "$PIDF"
		exit 3
	fi
	pid="$(cat "$PIDF")"
	kill "$pid" 2>/dev/null
	i=0
	while [ "$i" -lt 20 ]; do
		kill -0 "$pid" 2>/dev/null || break
		i=$(( i + 1 ))
		sleep 0.1
	done
	kill -9 "$pid" 2>/dev/null || true
	rm -f "$PIDF"
	echo "Stopped (PID $pid)" >&2
	exit 0
	;;

status)
	if running; then
		echo "Running: PID $(cat "$PIDF")"
		if [ -s "$SHOT" ]; then
			echo "Latest frame: $(wc -c < "$SHOT") bytes  $(date -r "$SHOT" '+%H:%M:%S' 2>/dev/null)"
			complete "$SHOT" && echo "Integrity: FFD9 at tail (safe to copy)" || echo "Integrity: no FFD9 yet (being overwritten, retry later)"
		else
			echo "Latest frame: none yet"
		fi
		exit 0
	fi
	echo "Not running"
	exit 3
	;;

photo)
	if ! running; then
		echo "Stream is not running. Run ./stream.sh start first" >&2
		exit 3
	fi

	# 文件名带毫秒：常开流下一秒钟内可能拍多张，只到秒会互相覆盖（实测踩过）
	TS="$(date +%Y%m%d_%H%M%S)_$(date +%N | cut -c1-3)"
	if [ -z "$OUT" ]; then
		DIR="$(photo_root ffmpeg "$HERE")/$(date +%Y%m%d_%H)"
		mkdir -p "$DIR" || exit 2
		OUT="$DIR/${TS}_ffmpeg-stream.jpg"
	fi
	# 极端情况仍撞名（同毫秒）时补序号，绝不覆盖已有文件
	if [ -e "$OUT" ]; then
		n=1
		while [ -e "${OUT%.jpg}_$n.jpg" ]; do n=$(( n + 1 )); done
		OUT="${OUT%.jpg}_$n.jpg"
	fi

	i=0
	while [ "$i" -lt 50 ]; do
		if complete "$SHOT"; then
			if cp "$SHOT" "$OUT" 2>/dev/null && complete "$OUT"; then
				echo "$OUT"
				exit 0
			fi
		fi
		i=$(( i + 1 ))
		sleep 0.02
	done

	echo "Still no complete frame after 50 retries (camera unplugged? see $LOG)" >&2
	rm -f "$OUT"
	exit 2
	;;

*)
	sed -n '2,27p' "$0" | sed 's/^# \{0,1\}//'
	echo
	echo "Subcommands: start | stop | status | photo"
	exit 1
	;;
esac
