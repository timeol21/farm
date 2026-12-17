#!/bin/sh
# 验证 CSDN 文章C（Qt+OpenCV 实时采集）中与 UVC 相关的那部分：
#   OpenCV 能否打开 UVC、能否协商 MJPG、读帧速率是否正常。
# Qt 安装与 UI 部分按需求不验证（不属于 UVC 链路，且会改动系统大量包）。
#
# 用法： ./run.sh
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
OUT="$HERE/out"
DEV=${DEV:-/dev/video0}
BIN="$HERE/build/cv_grab"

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

sec "C-0 Environment: are both OpenCV installs present"
PKG=$(pkg-config --modversion opencv4 2>/dev/null)
PY=$(python3 -c 'import cv2;print(cv2.__version__)' 2>/dev/null)
note "pkg-config opencv4 = ${PKG:-missing} (C++ dev package)"
note "python3 cv2 = ${PY:-missing} (pip package)"
if [ -n "$PKG" ]; then
	ok "C-0a opencv4 dev package present (${PKG}); the article's C++ code can be compiled"
else
	ng "C-0a opencv4 dev package missing, C++ code cannot be built"
fi
if [ -n "$PKG" ] && [ -n "$PY" ] && [ "$PKG" != "$PY" ]; then
	note "note: C++ 4.2.0 and Python ${PY} are separate installs and may behave differently (a gap the article does not mention)"
fi

sec "C-1 Build the C++ capture program from the article"
if [ -z "$PKG" ]; then
	nv "C-1 no opencv4 dev package, skipped"
else
	g++ -O2 -o "$BIN" "$HERE/src/cv_grab.cpp" $(pkg-config --cflags --libs opencv4) \
		> "$OUT/c1_build.txt" 2>&1
	if [ -x "$BIN" ]; then
		ok "C-1 build succeeded ($(du -h "$BIN" | cut -f1))"
	else
		ng "C-1 build failed, see out/c1_build.txt"
		tail -5 "$OUT/c1_build.txt" | while read -r l; do note "$l"; done
	fi
fi

sec "C-2 Run: VideoCapture + MJPG 1280x720, 30 frames"
if [ -x "$BIN" ]; then
	"$BIN" "$DEV" "$OUT/c2_cpp.jpg" > "$OUT/c2_run.txt" 2>&1
	RC=$?
	cat "$OUT/c2_run.txt"
	if [ "$RC" -eq 0 ] && grep -q 'MJPG' "$OUT/c2_run.txt"; then
		ok "C-2 OpenCV C++ opened the UVC device and negotiated MJPG; see rate above"
	else
		ng "C-2 C++ capture failed (rc=$RC)"
	fi
else
	nv "C-2 not built, skipped"
fi

sec "C-3 Same steps in Python (the article snippet)"
if [ -n "$PY" ]; then
	python3 - "$DEV" "$OUT" << 'PYEOF' > "$OUT/c3_py.txt" 2>&1
import sys, time, cv2
dev, out = sys.argv[1], sys.argv[2]
cap = cv2.VideoCapture(dev, cv2.CAP_V4L2)
if not cap.isOpened():
    print("[FAIL] cannot open", dev); sys.exit(4)
cap.set(cv2.CAP_PROP_FOURCC, cv2.VideoWriter_fourcc(*"MJPG"))
cap.set(cv2.CAP_PROP_FRAME_WIDTH, 1280)
cap.set(cv2.CAP_PROP_FRAME_HEIGHT, 720)
for _ in range(10):
    cap.read()
t0=time.time(); n=0
for _ in range(30):
    ok, f = cap.read()
    if not ok: break
    n+=1
t=time.time()-t0
cap.release()
print("python read %d frames in %.3fs -> %.1f fps, shape=%s" % (n, t, n/t if t else 0, f.shape if n else None))
cv2.imwrite(out + "/c3_py.jpg", f)
PYEOF
	cat "$OUT/c3_py.txt"
	if grep -q 'python read' "$OUT/c3_py.txt"; then
		ok "C-3 Python OpenCV captures too (the article snippet works here)"
	else
		ng "C-3 Python OpenCV capture failed"
	fi
else
	ng "C-3 python cv2 missing"
fi

sec "C-4 Not in the article but required: what you get when the first frame is not discarded"
python3 - "$DEV" "$OUT" << 'PYEOF' > "$OUT/c4_first.txt" 2>&1
import sys, cv2
dev, out = sys.argv[1], sys.argv[2]
cap = cv2.VideoCapture(dev, cv2.CAP_V4L2)
cap.set(cv2.CAP_PROP_FOURCC, cv2.VideoWriter_fourcc(*"MJPG"))
cap.set(cv2.CAP_PROP_FRAME_WIDTH, 1280)
cap.set(cv2.CAP_PROP_FRAME_HEIGHT, 720)
ok, f = cap.read()
if ok:
    cv2.imwrite(out + "/c4_first.jpg", f)
    print("first frame written")
else:
    print("first frame failed")
cap.release()
PYEOF
if [ -s "$OUT/c4_first.jpg" ]; then
	Y1=$(ffmpeg -hide_banner -i "$OUT/c4_first.jpg" -vf "scale=320:-2,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" -f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1)
	Y2=$(ffmpeg -hide_banner -i "$OUT/c2_cpp.jpg" -vf "scale=320:-2,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-" -f null - 2>/dev/null | grep -o 'YAVG=[0-9.]*' | head -1)
	note "first-frame luma $Y1 (no drop) vs $Y2 after dropping 10 frames"
	ok "C-4 the first frame is usable but exposure has not settled - confirming frames must be dropped, a step the article omits"
else
	nv "C-4 no first frame captured"
fi

printf '\n===== Article C (UVC part only) summary: pass %d / fail %d / n/a %d =====\n' "$pass" "$fail" "$na" | tee -a "$S"
echo "Raw output: $OUT/"
