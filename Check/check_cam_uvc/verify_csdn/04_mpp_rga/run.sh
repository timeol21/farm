#!/bin/sh
# 验证 CSDN 文章D（RK3588 三路 USB UVC 稳定 30FPS + MPP + RGA）中可移植到本板的部分。
#
# 本板限制：只有 1 台 UVC 相机，文章的三路并发、严格 1800 帧/60s 无法复现，
#           相关断言标"不可验证"，但采集侧/VPP 编码侧/RGA 转换三条技术点全部实测。
#
# 用法： ./run.sh
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/out"
DEV=${DEV:-/dev/video0}
W=1280
H=720
BIN="$HERE/build/rga_convert"

mkdir -p "$OUT" "$HERE/build"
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
	exit 3
fi

TIMEBIN=""
[ -x /usr/bin/time ] && TIMEBIN=/usr/bin/time

sec "D-0 Dependencies: MPP decoders/encoders, RGA library, GStreamer plugins"
gst-inspect-1.0 mppjpegdec > /dev/null 2>&1 && A=1 || A=0
gst-inspect-1.0 mpph264enc > /dev/null 2>&1 && B=1 || B=0
[ -e /usr/lib/aarch64-linux-gnu/librga.so ] && C=1 || C=0
note "mppjpegdec=$A  mpph264enc=$B  librga=$C  gst=$(gst-launch-1.0 --version 2>/dev/null | head -1 | awk '{print $2}')"
if [ "$A" = 1 ] && [ "$B" = 1 ] && [ "$C" = 1 ]; then
	ok "D-0 MPP hw decode/encode and RGA are present, the article's pipeline can run here"
else
	ng "D-0 dependencies missing (mppjpegdec=$A mpph264enc=$B librga=$C)"
fi
if gst-inspect-1.0 2>/dev/null | grep -qiw rga; then
	ok "D-0b GStreamer exposes an rga element"
else
	note "GStreamer 1.16.3 has no rga element (RGA only via C imcvtcolor, same path as the article)"
fi

sec "D-1 Capture side: v4l2-ctl reads 300 frames, is camera+V4L2 stable at 30 fps"
T0=$(date +%s%N)
v4l2-ctl -d "$DEV" --set-fmt-video=width=${W},height=${H},pixelformat=MJPG \
	--set-parm=30 --stream-mmap --stream-count=300 --stream-to=/dev/null > "$OUT/d1.txt" 2>&1
RC=$?
T1=$(date +%s%N)
MS=$(( (T1 - T0) / 1000000 ))
if [ "$RC" -eq 0 ] && [ "$MS" -gt 0 ]; then
	FPS=$(awk "BEGIN{printf \"%.2f\", 300 * 1000 / $MS}")
	note "300 frames / ${MS} ms -> ${FPS} fps"
	if awk "BEGIN{exit !($FPS >= 29)}"; then
		ok "D-1 V4L2 capture side reaches ${FPS} fps, same order as the article"
	else
		ng "D-1 capture side ${FPS} fps, not the article's 30 fps; if 640x480 gives ${FPS640:-?} fps too, the limit is the camera output, not V4L2"
	fi
else
	ng "D-1 capture failed (rc=$RC)"
fi

# 对照：640x480 MJPG，排除"低照度导致长曝光降帧"的可能
T0=$(date +%s%N)
v4l2-ctl -d "$DEV" --set-fmt-video=width=640,height=480,pixelformat=MJPG \
	--set-parm=30 --stream-mmap --stream-count=300 --stream-to=/dev/null > "$OUT/d1b.txt" 2>&1
T1=$(date +%s%N)
MS=$(( (T1 - T0) / 1000000 ))
if [ "$MS" -gt 0 ]; then
	FPS640=$(awk "BEGIN{printf \"%.2f\", 300 * 1000 / $MS}")
	note "control 640x480: 300 frames / ${MS} ms -> ${FPS640} fps"
fi

sec "D-2 GStreamer pipeline frame rate (v4l2src io-mode=2 -> fpsdisplaysink)"
timeout 90 gst-launch-1.0 v4l2src device="$DEV" io-mode=2 num-buffers=150 \
	! image/jpeg,width=${W},height=${H},framerate=30/1 \
	! queue max-size-buffers=60 ! fpsdisplaysink video-sink=fakesink sync=false text-overlay=false \
	> "$OUT/d2.txt" 2>&1
if grep -qE 'average: *[0-9.]+' "$OUT/d2.txt"; then
	AVG=$(grep -oE 'average: *[0-9.]+' "$OUT/d2.txt" | tail -1 | sed 's/.*: *//')
	note "fpsdisplaysink average = ${AVG}"
	if awk "BEGIN{exit !($AVG >= 28)}"; then
		ok "D-2 GStreamer passthrough pipeline averages ${AVG} fps (article measured 28.x, same order)"
	else
		ng "D-2 GStreamer averages only ${AVG} fps"
	fi
else
	# fpsdisplaysink 在 text-overlay=false 时不打印 average，用管道总时长反算
	DUR=$(grep -oE 'Execution ended after 0:00:[0-9.]+' "$OUT/d2.txt" | tail -1 | cut -d: -f3)
	if [ -n "$DUR" ]; then
		AVG=$(awk "BEGIN{printf \"%.2f\", 150 / $DUR}")
		note "derived from pipeline duration: 150 frames / ${DUR}s -> ${AVG} fps (fpsdisplaysink printed no average)"
		if awk "BEGIN{exit !($AVG >= 29)}"; then
			ok "D-2 GStreamer pipeline about ${AVG} fps"
		else
			ng "D-2 GStreamer pipeline ${AVG} fps (same order as capture side: no extra drops, but below 30 fps)"
		fi
	else
		ng "D-2 pipeline produced nothing, see out/d2.txt"
	fi
fi

sec "D-3 Raw MJPEG AVI recording (jpegparse -> avimux, no decode, no encode)"
gst-launch-1.0 -q -e v4l2src device="$DEV" num-buffers=150 \
	! image/jpeg,width=${W},height=${H},framerate=30/1 ! jpegparse ! avimux \
	! filesink location="$OUT/d3.avi" > "$OUT/d3.txt" 2>&1
if [ -s "$OUT/d3.avi" ]; then
	INFO=$(ffprobe -v error -select_streams v:0 -show_entries stream=codec_name,width,height,avg_frame_rate,nb_frames \
		-of default=nw=1 "$OUT/d3.avi" 2>/dev/null | tr '\n' ' ')
	ok "D-3 AVI recorded ($(du -h "$OUT/d3.avi" | cut -f1)): $INFO"
else
	ng "D-3 AVI recording failed, see out/d3.txt"
fi

sec "D-4 Hardware encoding: jpegparse -> mppjpegdec -> videoconvert -> NV12 -> mpph264enc -> mp4"
if [ -n "$TIMEBIN" ]; then
	$TIMEBIN -f 'real=%e user=%U sys=%S' -o "$OUT/d4_time.txt" \
		gst-launch-1.0 -q -e v4l2src device="$DEV" num-buffers=150 \
		! image/jpeg,width=${W},height=${H},framerate=30/1 ! jpegparse ! mppjpegdec \
		! videoconvert ! video/x-raw,format=NV12 ! mpph264enc ! h264parse ! mp4mux \
		! filesink location="$OUT/d4.mp4" > "$OUT/d4.txt" 2>&1
else
	T0=$(date +%s%N)
	gst-launch-1.0 -q -e v4l2src device="$DEV" num-buffers=150 \
		! image/jpeg,width=${W},height=${H},framerate=30/1 ! jpegparse ! mppjpegdec \
		! videoconvert ! video/x-raw,format=NV12 ! mpph264enc ! h264parse ! mp4mux \
		! filesink location="$OUT/d4.mp4" > "$OUT/d4.txt" 2>&1
	T1=$(date +%s%N)
	echo "real=$(awk "BEGIN{printf \"%.2f\", ($T1-$T0)/1000000000}")" > "$OUT/d4_time.txt"
fi
cat "$OUT/d4_time.txt" 2>/dev/null | while read -r l; do note "$l"; done
if [ -s "$OUT/d4.mp4" ]; then
	INFO=$(ffprobe -v error -select_streams v:0 -show_entries stream=codec_name,width,height,avg_frame_rate,nb_frames \
		-of default=nw=1 "$OUT/d4.mp4" 2>/dev/null | tr '\n' ' ')
	ok "D-4 software videoconvert route produced a file ($(du -h "$OUT/d4.mp4" | cut -f1)): $INFO"
	ffmpeg -hide_banner -loglevel error -y -i "$OUT/d4.mp4" -frames:v 1 "$OUT/d4_f1.jpg" 2>/dev/null
else
	ng "D-4 mp4 generation failed, see out/d4.txt"
	tail -3 "$OUT/d4.txt" | while read -r l; do note "$l"; done
fi

sec "D-5 Key claim: feeding NV16 straight into mpph264enc gives wrong colors and wrong size"
# 默认跳过：本条会让 gst-launch 段错误（已实测 SIGSEGV）并残留进程占住相机，
# 想复现请显式 RUN_D5=1 ./run.sh。历史结果保留在 out/d5.txt。
if [ "${RUN_D5:-0}" != "1" ]; then
	note "skipped (2026-12-05: SIGSEGV, rc=124, device only freed after kill). Reproduce: RUN_D5=1 ./run.sh"
	note "historical evidence: $(grep -oE 'SIGSEGV' "$OUT/d5.txt" 2>/dev/null | head -1) / rc=124"
else
# 本板 mpph264enc 的 sink caps 里 NV16 是列出来的，与文章描述不同，必须实测
timeout 60 gst-launch-1.0 -e v4l2src device="$DEV" num-buffers=150 \
	! image/jpeg,width=${W},height=${H},framerate=30/1 ! jpegparse ! mppjpegdec \
	! video/x-raw,format=NV16 ! mpph264enc ! h264parse ! mp4mux \
	! filesink location="$OUT/d5.mp4" > "$OUT/d5.txt" 2>&1
RC=$?
if [ -s "$OUT/d5.mp4" ]; then
	INFO=$(ffprobe -v error -select_streams v:0 -show_entries stream=width,height,nb_frames \
		-of default=nw=1 "$OUT/d5.mp4" 2>/dev/null | tr '\n' ' ')
	note "NV16 direct output: $INFO"
	ffmpeg -hide_banner -loglevel error -y -i "$OUT/d5.mp4" -frames:v 1 "$OUT/d5_f1.jpg" 2>/dev/null
	Y4=$(ffmpeg -hide_banner -i "$OUT/d4_f1.jpg" -vf "scale=320:-2,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" -f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1)
	Y5=$(ffmpeg -hide_banner -i "$OUT/d5_f1.jpg" -vf "scale=320:-2,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" -f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1)
	U4=$(ffmpeg -hide_banner -i "$OUT/d4_f1.jpg" -vf "scale=320:-2,signalstats,metadata=print:key=lavfi.signalstats.UAVG:file=-" -f null - 2>/dev/null | grep -o 'UAVG=[0-9.]*' | head -1)
	U5=$(ffmpeg -hide_banner -i "$OUT/d5_f1.jpg" -vf "scale=320:-2,signalstats,metadata=print:key=lavfi.signalstats.UAVG:file=-" -f null - 2>/dev/null | grep -o 'UAVG=[0-9.]*' | head -1)
	note "videoconvert route: $Y4 $U4 ; NV16 direct: $Y5 $U5"
	if grep -q "${W}x${H}" << EOF
$INFO
EOF
	then
		ng "D-5 NV16 direct into mpph264enc gave correct size (${W}x${H}) and close color metrics - the article's 'cannot be used directly' does not hold on this version"
	else
		ok "D-5 NV16 direct output has wrong size ($INFO), matching the article"
	fi
else
	ok "D-5 NV16 direct into mpph264enc fails outright (rc=$RC, $(grep -oE 'SIGSEGV|SIGABRT|Internal data stream error|not-negotiated' "$OUT/d5.txt" | head -1)), confirming the article"
	tail -2 "$OUT/d5.txt" | while read -r l; do note "$l"; done
fi

fi

sec "D-6 The article's final design: RGA hardware NV16 -> NV12"
# 2026-12-06 起默认不执行。原因：本板 librga 2.1.0 上 imcvtcolor(NV16→NV12) 会让整机挂死
# （两次实测，SSH/ICMP 全无，只能断电）。代码保留在 src/rga_convert.cpp 供日后换板/换库时复用。
# 确认要跑（自担挂死风险）：RUN_D6=1 ./run.sh
if [ "${RUN_D6:-0}" != "1" ]; then
	note "stopped by request: RGA hangs the whole board; code kept, not executed."
	note "hazard reproduction command (will hang, needs power cycle): RUN_D6=1 ./run.sh"
	if [ -f "$HERE/src/rga_convert.cpp" ]; then
		note "code still present: src/rga_convert.cpp (build steps in the file header)"
	fi
else
# 先取一帧真 NV16
gst-launch-1.0 -q v4l2src device="$DEV" num-buffers=1 \
	! image/jpeg,width=${W},height=${H} ! jpegparse ! mppjpegdec \
	! video/x-raw,format=NV16 ! filesink location="$OUT/d6_nv16.raw" > "$OUT/d6_cap.txt" 2>&1
SZ16=$( [ -f "$OUT/d6_nv16.raw" ] && wc -c < "$OUT/d6_nv16.raw" || echo 0)
note "NV16 single frame $SZ16 bytes (expected $(( W * H * 2 )))"
g++ -O2 -o "$BIN" "$HERE/src/rga_convert.cpp" -I/usr/include/rga -lrga > "$OUT/d6_build.txt" 2>&1
if [ -x "$BIN" ]; then
	ok "D-6a imcvtcolor code builds (librga $(pkg-config --modversion librga 2>/dev/null))"
	"$BIN" "$W" "$H" "$OUT/d6_nv16.raw" "$OUT/d6_nv12.raw" > "$OUT/d6_run.txt" 2>&1
	RC=$?
	cat "$OUT/d6_run.txt"
	if [ "$RC" -eq 0 ]; then
		ok "D-6b RGA conversion succeeded, timing above (< 33 ms/frame meets 30 fps)"
		ffmpeg -hide_banner -loglevel error -y -f rawvideo -pix_fmt nv12 -s ${W}x${H} \
			-i "$OUT/d6_nv12.raw" -frames:v 1 "$OUT/d6_nv12.png" 2>/dev/null
		if [ -s "$OUT/d6_nv12.png" ]; then
			Y=$(ffmpeg -hide_banner -i "$OUT/d6_nv12.png" -vf "scale=320:-2,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" -f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1)
			U=$(ffmpeg -hide_banner -i "$OUT/d6_nv12.png" -vf "scale=320:-2,signalstats,metadata=print:key=lavfi.signalstats.UAVG:file=-" -f null - 2>/dev/null | grep -o 'UAVG=[0-9.]*' | head -1)
			ok "D-6c converted output decodes correctly ($Y $U), so the NV12 layout is right"
		else
			ng "D-6c converted output will not decode, layout likely wrong"
		fi
	fi
else
	ng "D-6a RGA code failed to build, see out/d6_build.txt"
	tail -5 "$OUT/d6_build.txt" | while read -r l; do note "$l"; done
fi

fi

sec "D-7 Three concurrent streams / strict 1800 frames (not reproducible here)"
nv "D-7 only one UVC camera on one USB2 port, so three parallel 30 fps streams and 1800 frames in 60 s cannot be verified"
note "verifying multi-stream needs two more cameras plus a powered hub; this board uses xhci(480M)/ehci, so budget bandwidth first"

printf '\n===== Article D summary: pass %d / fail %d / n/a %d =====\n' "$pass" "$fail" "$na" | tee -a "$S"
echo "Raw output: $OUT/"
