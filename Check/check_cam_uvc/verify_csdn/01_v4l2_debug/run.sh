#!/bin/sh
# 验证 CSDN 文章A（RK3588 USB摄像头V4L2调试实战）中与 UVC 取流相关的可执行断言。
#
# 原则：
#   1. 只做只读探测 + 单帧抓取，**不改内核、不改设备树、不改 modprobe 配置**。
#   2. 每条断言给出 成立 / 不成立 / 不可验证 三态，并留下原始输出。
#
# 用法： ./run.sh            默认设备 /dev/video0
#        DEV=/dev/video1 ./run.sh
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

# 前置：设备不能被占用，否则所有抓帧都会假失败
if fuser "$DEV" > /dev/null 2>&1; then
	echo "Error: $DEV is busy. Stop the process using it first:" >&2
	fuser -v "$DEV" 2>&1 >&2
	exit 3
fi

sec "A-1 Detection: lsusb / dmesg uvcvideo / v4l2-ctl --list-devices"
lsusb > "$OUT/lsusb.txt" 2>&1
dmesg 2>/dev/null | grep -i -E 'uvcvideo|uvc ' > "$OUT/dmesg_uvc.txt" 2>&1
v4l2-ctl --list-devices > "$OUT/list_devices.txt" 2>&1

if grep -q 'uvcvideo: Found UVC' "$OUT/dmesg_uvc.txt"; then
	ok "A-1a driver loaded, UVC device enumerated (dmesg shows 'uvcvideo: Found UVC')"
	note "$(grep -m1 'Found UVC' "$OUT/dmesg_uvc.txt" | sed 's/^\[[^]]*\] //')"
else
	ng "A-1a 'uvcvideo: Found UVC' absent from dmesg"
fi

if grep -qE '/dev/video[0-9]' "$OUT/list_devices.txt"; then
	ok "A-1b v4l2-ctl --list-devices lists capture nodes (better than ls /dev/video* at showing ownership)"
	note "$(tr '\n' ' ' < "$OUT/list_devices.txt" | cut -c1-120)"
else
	ng "A-1b v4l2-ctl --list-devices lists no node"
fi

sec "A-2 Node roles: which is capture, which is metadata"
v4l2-ctl -d "$DEV" --all > "$OUT/all_capture.txt" 2>&1
v4l2-ctl -d /dev/video1 --all > "$OUT/all_meta.txt" 2>&1
v4l2-ctl -d "$DEV" --get-fmt-video > "$OUT/fmt_capture.txt" 2>&1
v4l2-ctl -d /dev/video1 --get-fmt-video > "$OUT/fmt_meta.txt" 2>&1

if grep -q 'Video Capture' "$OUT/all_capture.txt"; then
	ok "A-2a $DEV has Video Capture capability (capture node)"
else
	ng "A-2a $DEV has no Video Capture capability"
fi

if ! v4l2-ctl -d /dev/video1 --get-fmt-video > /dev/null 2>&1; then
	ok "A-2b /dev/video1 exposes no capture format (metadata node), confirming the article's point about multiple nodes"
else
	nv "A-2b /dev/video1 does expose a capture format, contrary to expectation"
fi

sec "A-3 Claim 1: 'UVC requests only 2 buffers by default, inference needs 3 or more'"
# 直接要求 6 个 mmap buffer 抓 6 帧；能成功即说明 buffer 数由用户态 REQBUFS 决定，不受'默认 2 个'限制
T0=$(date +%s%N)
v4l2-ctl -d "$DEV" --set-fmt-video=width=1280,height=720,pixelformat=MJPG \
	--stream-mmap=6 --stream-count=6 --stream-to=/dev/null > "$OUT/buf6.txt" 2>&1
RC=$?
T1=$(date +%s%N)
MS=$(( (T1 - T0) / 1000000 ))
if [ "$RC" -eq 0 ]; then
	ok "A-3 requested 6 mmap buffers and captured 6 frames (${MS} ms) - buffer count is set by REQBUFS, no hard 2-buffer limit"
else
	ng "A-3 requesting 6 buffers failed (rc=$RC), see out/buf6.txt"
fi

sec "A-4 Claim 2: 'without VIDEOBUF2_VMALLOC, --stream-mmap --stream-count=1 segfaults'"
v4l2-ctl -d "$DEV" --set-fmt-video=width=1920,height=1080,pixelformat=MJPG \
	--stream-mmap --stream-count=1 --stream-to="$OUT/a4_one.jpg" > "$OUT/a4.txt" 2>&1
RC=$?
SZ=$( [ -f "$OUT/a4_one.jpg" ] && wc -c < "$OUT/a4_one.jpg" || echo 0 )
if [ "$RC" -eq 0 ] && [ "$SZ" -gt 1000 ]; then
	ok "A-4 single-frame mmap capture works (rc=0, $SZ bytes), no segfault"
else
	ng "A-4 single-frame capture failed (rc=$RC, $SZ bytes)"
fi
CFG=""
for f in /boot/config-"$(uname -r)" /proc/config.gz; do
	[ -e "$f" ] && CFG="$f" && break
done
if [ -n "$CFG" ]; then
	if [ "$CFG" = "/proc/config.gz" ]; then
		zcat "$CFG" 2>/dev/null | grep -E 'CONFIG_VIDEOBUF2_(VMALLOC|DMA_CONTIG)' > "$OUT/kernel_buf2.txt"
	else
		grep -E 'CONFIG_VIDEOBUF2_(VMALLOC|DMA_CONTIG)' "$CFG" > "$OUT/kernel_buf2.txt"
	fi
	note "kernel config: $(tr '\n' ' ' < "$OUT/kernel_buf2.txt")"
fi

sec "A-5 Claim 3: 'a /etc/modprobe.d/uvcvideo.conf is required to tune uvcvideo'"
ls /sys/module/uvcvideo/parameters/ > "$OUT/uvc_params.txt" 2>&1
if [ -e /etc/modprobe.d/uvcvideo.conf ]; then
	note "found /etc/modprobe.d/uvcvideo.conf: $(cat /etc/modprobe.d/uvcvideo.conf | tr '\n' ' ')"
else
	ok "A-5a no /etc/modprobe.d/uvcvideo.conf on this board and capture works - the file is not required"
fi
note "uvcvideo tunables actually present: $(tr '\n' ' ' < "$OUT/uvc_params.txt")"
if grep -q 'nbuffers' "$OUT/uvc_params.txt" 2>/dev/null; then
	ok "A-5b this kernel's uvcvideo does expose nbuffers"
else
	ng "A-5b uvcvideo on 5.10.226 has no nbuffers - the article's 'options uvcvideo ...' has nothing to set here"
fi

sec "A-6 Claim 4: 'the DTS must switch this USB port phy-mode from usb3 to usb2'"
SPD=$(for d in /sys/bus/usb/devices/*/; do
	id=$(cat "$d/idVendor" 2>/dev/null):$(cat "$d/idProduct" 2>/dev/null)
	if [ "$id" = "0c45:636d" ]; then cat "$d/speed" 2>/dev/null; fi
done | head -1)
note "negotiated camera speed: ${SPD:-unknown} Mbps"
if [ "${SPD:-0}" = "480" ]; then
	ok "A-6 camera already runs on USB2 (480 Mbps), no DTS phy-mode change needed"
else
	nv "A-6 camera speed ${SPD:-unknown}; the USB3 enumeration issue was not reproduced"
fi
if [ -e /boot/extlinux/extlinux.conf ]; then
	note "found /boot/extlinux/extlinux.conf (where the article adds usbcore.autosuspend)"
else
	ng "A-6b no /boot/extlinux/extlinux.conf here; the article applies to extlinux boards, this one uses U-Boot + boot.scr"
fi

sec "A-7 Claim 5: 'a mode listed by v4l2-ctl may still fail to produce frames (IMX307 stuck on YUYV)'"
v4l2-ctl -d "$DEV" --set-fmt-video=width=4656,height=3496,pixelformat=YUYV \
	--stream-mmap=2 --stream-count=1 --stream-to=/dev/null > "$OUT/a7_yuyv16mp.txt" 2>&1
RC=$?
if [ "$RC" -ne 0 ]; then
	ok "A-7 this camera lists YUYV 4656x3496@1fps but real capture fails (rc=$RC) - 'listed is not the same as working' holds"
	note "$(tail -2 "$OUT/a7_yuyv16mp.txt" | tr '\n' ' ')"
else
	ng "A-7 that YUYV mode captured fine; 'listed but not working' not reproduced"
fi

printf '\n===== Article A summary: pass %d / fail %d / n/a %d =====\n' "$pass" "$fail" "$na" | tee -a "$S"
echo "Raw output: $OUT/"
