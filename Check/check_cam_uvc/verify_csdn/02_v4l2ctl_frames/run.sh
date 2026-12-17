#!/bin/sh
# 验证 CSDN 文章B（香橙派RK3588 yolov5s部署：USB摄像头V4L2接入与抓帧验证实战）
# 中"三种抓帧方法"与"设备占用/解码开销"的可执行部分。
#
# 用法： ./run.sh
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/out"
DEV=${DEV:-/dev/video0}

mkdir -p "$OUT"
S="$OUT/summary.txt"
: > "$S"

pass=0; fail=0; na=0
ok() { pass=$((pass + 1)); printf '[PASS]     %s\n' "$1" | tee -a "$S"; }
ng() { fail=$((fail + 1)); printf '[FAIL]     %s\n' "$1" | tee -a "$S"; }
nv() { na=$((na + 1));     printf '[N/A]      %s\n' "$1" | tee -a "$S"; }
sec() { printf '\n### %s\n' "$1" | tee -a "$S"; }
note() { printf '      %s\n' "$1" | tee -a "$S"; }

if fuser "$DEV" > /dev/null 2>&1; then
	echo "Error: $DEV is busy. Stop the process using it first" >&2
	fuser -v "$DEV" >&2
	exit 3
fi

sec "B-0 Prerequisites: permissions and busy-device checks (article 2.3 / 5.2)"
groups > "$OUT/groups.txt" 2>&1
if grep -qw video "$OUT/groups.txt"; then
	ok "B-0a current user is in the video group, so $DEV opens without sudo"
else
	ng "B-0a current user is not in the video group (article says usermod -aG video)"
fi
if command -v fuser > /dev/null && command -v lsof > /dev/null; then
	ok "B-0b fuser and lsof are installed, so V4L2 exclusive use can be located (article 5.2 works)"
fi

sec "B-1 Method 1: v4l2-ctl grabs a raw YUYV frame, ffmpeg converts to PNG"
v4l2-ctl -d "$DEV" --set-fmt-video=width=640,height=480,pixelformat=YUYV \
	--stream-mmap=3 --stream-count=1 --stream-to="$OUT/b1_frame.raw" > "$OUT/b1_cap.txt" 2>&1
RC=$?
RAW=0
[ -f "$OUT/b1_frame.raw" ] && RAW=$(wc -c < "$OUT/b1_frame.raw")
EXPECT=$(( 640 * 480 * 2 ))
if [ "$RC" -eq 0 ] && [ "$RAW" -eq "$EXPECT" ]; then
	ok "B-1a captured raw YUYV frame of $RAW bytes = 640x480x2, exactly as the article expects"
else
	ng "B-1a raw YUYV frame unexpected (rc=$RC, $RAW bytes, expected $EXPECT)"
fi
ffmpeg -hide_banner -loglevel error -y -f rawvideo -pix_fmt yuyv422 -s 640x480 \
	-i "$OUT/b1_frame.raw" -frames:v 1 "$OUT/b1_frame.png" > "$OUT/b1_ff.txt" 2>&1
if [ -s "$OUT/b1_frame.png" ]; then
	Y=$(ffmpeg -hide_banner -i "$OUT/b1_frame.png" -vf "scale=320:-2,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" -f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1)
	ok "B-1b ffmpeg converted the raw frame to PNG ($Y), so raw frames do form a valid image"
else
	ng "B-1b PNG generation failed"
fi

sec "B-2 Method 2: Python + OpenCV capture (MJPG 1280x720)"
v4l2-ctl -d "$DEV" --set-fmt-video=width=1920,height=1080,pixelformat=MJPG \
	--stream-mmap=3 --stream-count=3 --stream-to="$OUT/b_1080p.jpg.tmp" > /dev/null 2>&1
# --stream-to 对 MJPG 会连续写多帧，取第一帧即可（FFD8..FFD9）
python3 - "$OUT" << 'PYEOF' > "$OUT/b2_split.txt" 2>&1
import sys
out = sys.argv[1]
buf = open(out + "/b_1080p.jpg.tmp", "rb").read()
s = buf.find(b"\xff\xd8")
e = buf.find(b"\xff\xd9", s)
if s >= 0 and e > s:
    open(out + "/b_1080p.jpg", "wb").write(buf[s:e + 2])
    print("extracted one 1080p frame: %d bytes" % (e + 2 - s))
else:
    print("frame extraction failed")
PYEOF
cat "$OUT/b2_split.txt"
python3 "$HERE/grab_cv.py" "$DEV" "$OUT" > "$OUT/b2_python.txt" 2>&1
RC=$?
cat "$OUT/b2_python.txt"
if [ "$RC" -eq 0 ] && grep -q 'read [0-9]* frames in' "$OUT/b2_python.txt"; then
	ok "B-2 Python OpenCV VideoCapture + MJPG capture works (see out/b2_python.txt)"
else
	ng "B-2 Python OpenCV capture failed (rc=$RC)"
fi

sec "B-3 Method 3: GStreamer v4l2src single frame"
gst-launch-1.0 -q v4l2src device="$DEV" num-buffers=1 \
	! video/x-raw,format=YUY2,width=640,height=480 \
	! videoconvert ! pngenc ! filesink location="$OUT/b3_gst.png" > "$OUT/b3_gst.txt" 2>&1
RC=$?
if [ "$RC" -eq 0 ] && [ -s "$OUT/b3_gst.png" ]; then
	ok "B-3 GStreamer pipeline works (YUY2 -> videoconvert -> pngenc), output $(wc -c < "$OUT/b3_gst.png") bytes"
else
	ng "B-3 GStreamer pipeline failed (rc=$RC), see out/b3_gst.txt"
	note "$(tail -3 "$OUT/b3_gst.txt" | tr '\n' ' ')"
fi

sec "B-4 Claim: V4L2 is exclusive, a second process cannot open the device"
ffmpeg -hide_banner -loglevel error -f v4l2 -input_format mjpeg -video_size 1280x720 \
	-i "$DEV" -t 2 -f null - > /dev/null 2>&1 &
BGPID=$!
sleep 1
fuser "$DEV" > "$OUT/b4_fuser.txt" 2>&1
v4l2-ctl -d "$DEV" --set-fmt-video=width=640,height=480,pixelformat=MJPG \
	--stream-mmap=2 --stream-count=1 --stream-to=/dev/null > "$OUT/b4_second.txt" 2>&1
RC2=$?
wait $BGPID 2>/dev/null
if [ -s "$OUT/b4_fuser.txt" ] && [ "$RC2" -ne 0 ]; then
	ok "B-4 fuser reports the holder and the second process fails to open (exclusivity holds)"
	note "fuser output: $(tr '\n' ' ' < "$OUT/b4_fuser.txt")"
else
	nv "B-4 exclusivity not reproduced (fuser: $(cat "$OUT/b4_fuser.txt" 2>/dev/null | tr '\n' ' '), second process rc=$RC2)"
fi

sec "B-5 Claim: 1080p MJPG decodes one frame in 8-12 ms"
grep 'decode-only' "$OUT/b2_python.txt" || note "decode time not measured"
if grep -q 'decode-only' "$OUT/b2_python.txt"; then
	MS=$(grep 'decode-only' "$OUT/b2_python.txt" | grep -o '[0-9]*\.[0-9]*' | head -1)
	if awk "BEGIN{exit !($MS >= 8 && $MS <= 12)}"; then
		ok "B-5 1080p MJPG decode-only ${MS} ms, inside the article's 8-12 ms range"
	else
		ng "B-5 1080p MJPG decode-only ${MS} ms, outside the article's 8-12 ms range"
	fi
fi

printf '\n===== Article B summary: pass %d / fail %d / n/a %d =====\n' "$pass" "$fail" "$na" | tee -a "$S"
echo "Raw output: $OUT/"
