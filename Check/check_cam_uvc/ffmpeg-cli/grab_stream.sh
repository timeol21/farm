#!/bin/sh
# grab_stream.sh - method 3 (ffmpeg-cli): persistent stream, grab frames on demand
#
# Thin wrapper over stream.sh that adds automatic focus locking:
#   start  -> start the ffmpeg stream (-c:v copy, no transcode), then lock focus from
#             focus_profiles.conf
#   photo  -> copy one frame from memory and report the center sobel
#   stop   -> stop the stream (focus is lost afterwards, run start again next time)
#
# Split of duties: use this for bursts / parameter loops, grab_frame.sh for a single shot.
#
# Usage:
#   ./grab_stream.sh start [--size 4656x3496] [--focus N|auto] [--warm 6]
#   ./grab_stream.sh photo [--out /path/x.jpg] [--min-sharp X]
#   ./grab_stream.sh status
#   ./grab_stream.sh stop
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
SIZE=4656x3496
FOCUS=""
WARM=6
OUT=""
MINSHARP=0
NOSHARP=0
CMD=${1:-}
[ $# -gt 0 ] && shift

while [ $# -gt 0 ]; do
	case "$1" in
		--size)      SIZE="$2"; shift 2 ;;
		--focus)     FOCUS="$2"; shift 2 ;;
		--warm)      WARM="$2"; shift 2 ;;
		--out)       OUT="$2"; shift 2 ;;
		--min-sharp) MINSHARP="$2"; shift 2 ;;
		--no-sharp)  NOSHARP=1; shift ;;
		*) echo "Unknown option: $1" >&2; exit 1 ;;
	esac
done

sharp() {
	ffmpeg -hide_banner -i "$1" \
		-vf "crop=iw/2:ih/2,format=gray,sobel,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" \
		-f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1 | cut -d= -f2
}

case "$CMD" in
start)
	W=${SIZE%x*}; H=${SIZE#*x}
	# --wait 0：AE 收敛交给后面的锁焦预热一起等，避免重复等两次
	"$HERE/stream.sh" start --width "$W" --height "$H" --wait 0 || exit 2
	if [ "${FOCUS:-}" = "auto" ]; then
		"$HERE/focus_set.sh" auto || true
	elif [ -n "${FOCUS:-}" ]; then
		"$HERE/focus_set.sh" set "$FOCUS" || true
	else
		"$HERE/focus_set.sh" apply --warm "$WARM" || true
	fi

	# 锁焦后等一帧新帧（frame mtime 更新到锁焦之后），避免拿到旧帧
	SHOT="${UVC_TMPDIR:-/dev/shm}/uvc_stream.jpg"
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
	P=$("$HERE/stream.sh" photo ${OUT:+--out "$OUT"}) || exit $?
	echo "$P"
	if [ "${NOSHARP:-0}" = "1" ]; then
		S=""
	else
		S=$(sharp "$P")
	fi
	if [ -n "${S:-}" ]; then echo "center sobel: $S" >&2; fi
	if [ "${NOSHARP:-0}" != "1" ] && [ "${MINSHARP:-0}" -gt 0 ] 2>/dev/null; then
		if awk "BEGIN{exit !(${S:-0} < $MINSHARP)}"; then
			echo "[below] sobel ${S:-0} < threshold $MINSHARP" >&2
			exit 5
		fi
	fi
	;;

stop)   "$HERE/stream.sh" stop ;;
status) "$HERE/stream.sh" status ;;

*)
	sed -n '2,16p' "$0"
	exit 1
	;;
esac
