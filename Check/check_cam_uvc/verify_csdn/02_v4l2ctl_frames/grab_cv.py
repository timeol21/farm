#!/usr/bin/env python3
# 验证文章B「方法二：Python + OpenCV 抓帧」与「MJPG 解码开销」两条断言。
import sys
import time

import cv2

DEV = sys.argv[1] if len(sys.argv) > 1 else "/dev/video0"
OUT = sys.argv[2] if len(sys.argv) > 2 else "/tmp"


def open_cap(fourcc, w, h, fps=30):
    cap = cv2.VideoCapture(DEV, cv2.CAP_V4L2)
    if not cap.isOpened():
        return None
    cap.set(cv2.CAP_PROP_FOURCC, cv2.VideoWriter_fourcc(*fourcc))
    cap.set(cv2.CAP_PROP_FRAME_WIDTH, w)
    cap.set(cv2.CAP_PROP_FRAME_HEIGHT, h)
    cap.set(cv2.CAP_PROP_FPS, fps)
    return cap


print("cv2 版本：%s" % cv2.__version__)
print("V4L2 后端：%s" % ("可用" if hasattr(cv2, "CAP_V4L2") else "缺失"))
try:
    info = cv2.getBuildInformation()
    line = [x.strip() for x in info.splitlines() if "V4L" in x]
    print("buildinfo V4L：%s" % (line[0] if line else "(无该字段)"))
except Exception as exc:  # noqa: BLE001
    print("buildinfo 读取失败：%s" % exc)

cap = open_cap("MJPG", 1280, 720)
if cap is None:
    print("[不成立] cv2.VideoCapture(CAP_V4L2) 打不开 %s" % DEV)
    sys.exit(4)

print("实际协商：%.0fx%.0f  fourcc=%s  fps=%.0f"
      % (cap.get(cv2.CAP_PROP_FRAME_WIDTH), cap.get(cv2.CAP_PROP_FRAME_HEIGHT),
         "".join(chr(int(cap.get(cv2.CAP_PROP_FOURCC)) >> (8 * i) & 0xFF) for i in range(4)),
         cap.get(cv2.CAP_PROP_FPS)))

# 丢弃前 10 帧（自动曝光 + 对焦收敛）
for _ in range(10):
    cap.read()

t0 = time.time()
n = 0
shape = None
for _ in range(30):
    ok, frame = cap.read()
    if not ok:
        break
    shape = frame.shape
    n += 1
dt = time.time() - t0
cap.release()

if n == 0:
    print("[不成立] cap.read() 一帧都没拿到")
    sys.exit(5)

print("读 %d 帧耗时 %.3f s → %.1f fps；帧尺寸 %s" % (n, dt, n / dt, shape))
cv2.imwrite("%s/b_m2_opencv.jpg" % OUT, cv2.cvtColor(frame, cv2.COLOR_BGR2RGB) if False else frame)
print("留图：%s/b_m2_opencv.jpg" % OUT)

# 解码开销：对同一张 1080p MJPG 反复 imdecode，测纯解码耗时
jpg = "%s/b_1080p.jpg" % OUT
img = cv2.imread(jpg, cv2.IMREAD_COLOR)
if img is not None:
    raw = open(jpg, "rb").read()
    t0 = time.time()
    for _ in range(30):
        cv2.imdecode(__import__("numpy").frombuffer(raw, __import__("numpy").uint8), cv2.IMREAD_COLOR)
    dt = time.time() - t0
    print("1080p MJPG 纯解码：%.2f ms/帧（文章称 8~12 ms）" % (dt / 30 * 1000))
else:
    print("缺少 %s，跳过解码耗时测量" % jpg)
