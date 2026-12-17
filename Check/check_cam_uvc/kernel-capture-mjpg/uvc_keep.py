#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""uvc_keep.py —— 常开流"最新帧"保持器

作用：把内核采集程序的连续字节流拆成单帧，只保留"最新一帧"到 tmpfs 上的固定路径。
      这样拍照 = 拷一个文件（毫秒级），不需要重新起流，也不会让马达归位。

为什么需要它：
  1) capture 只会"抓 N 帧写一个文件"，没有常驻模式；要常开流必须自己拆分。
  2) MJPG 帧边界靠 FFD8/FFD9；YUYV 没有标记，只能按 W*H*2 定长切。
  3) 写文件必须原子替换（tmp + os.replace），否则读取方会拿到写了一半的帧。

用法：
  python3 uvc_keep.py --mode mjpeg --out /dev/shm/x.jpg --cmd "build/capture -f 1920x1080 -c 999999999 -o"
  python3 uvc_keep.py --mode yuyv  --out /dev/shm/x.raw --width 1920 --height 1080 --cmd "..."

状态文件（--state，默认 <out>.state）内容为 key=value，供脚本判断首帧是否就绪。
收到 SIGTERM/SIGINT 时结束子进程并退出。
"""
import argparse
import json
import os
import shlex
import signal
import subprocess
import sys
import time

SOI = b"\xff\xd8"
EOI = b"\xff\xd9"


def atomic_write(path, data):
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


def write_state(path, **kw):
    try:
        with open(path + ".tmp", "w", encoding="utf-8") as f:
            json.dump(kw, f)
        os.replace(path + ".tmp", path)
    except OSError:
        pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", required=True, choices=["mjpeg", "yuyv"])
    ap.add_argument("--out", required=True)
    ap.add_argument("--cmd", default="", help="要执行的采集命令，输出打到 stdout")
    ap.add_argument("--width", type=int, default=0)
    ap.add_argument("--height", type=int, default=0)
    ap.add_argument("--state", default="")
    args = ap.parse_args()

    state = args.state or (args.out + ".state")
    frame_size = 0
    if args.mode == "yuyv":
        if args.width <= 0 or args.height <= 0:
            print("yuyv 模式必须给 --width/--height", file=sys.stderr)
            return 2
        frame_size = args.width * args.height * 2

    if not args.cmd:
        print("缺少 --cmd", file=sys.stderr)
        return 2

    child = subprocess.Popen(shlex.split(args.cmd), stdout=subprocess.PIPE,
                             stderr=subprocess.DEVNULL, bufsize=0)

    stop = {"flag": False}

    def on_signal(signum, frame):
        stop["flag"] = True

    signal.signal(signal.SIGTERM, on_signal)
    signal.signal(signal.SIGINT, on_signal)

    write_state(state, status="starting", frames=0, fps=0.0)

    buf = bytearray()
    frames = 0
    t0 = time.time()
    latest_len = 0

    try:
        while not stop["flag"]:
            chunk = child.stdout.read(262144)
            if not chunk:
                break
            buf.extend(chunk)

            if args.mode == "mjpeg":
                # 反复截取"最后一个完整帧"：先找最后一个 SOI，再看其后是否有 EOI
                progress = True
                while progress and len(buf) > 4:
                    progress = False
                    last_soi = buf.rfind(SOI)
                    if last_soi < 0:
                        if len(buf) > 4:
                            del buf[:-4]
                        break
                    end = buf.find(EOI, last_soi + 2)
                    if end < 0:
                        # 最后一个 SOI 之后还没结束：保留它，丢掉更早的数据
                        if last_soi > 0:
                            del buf[:last_soi]
                        break
                    frame = bytes(buf[last_soi:end + 2])
                    atomic_write(args.out, frame)
                    latest_len = len(frame)
                    frames += 1
                    # 继续找是否还有更完整的帧在同一块缓冲里
                    del buf[:end + 2]
                    progress = True
            else:
                while len(buf) >= frame_size:
                    frame = bytes(buf[:frame_size])
                    del buf[:frame_size]
                    atomic_write(args.out, frame)
                    latest_len = frame_size
                    frames += 1

            if frames and (frames % 5 == 0):
                dt = max(time.time() - t0, 1e-6)
                write_state(state, status="running", frames=frames,
                            fps=round(frames / dt, 2), size=latest_len,
                            pid=os.getpid())
    finally:
        try:
            child.terminate()
            child.wait(timeout=2)
        except Exception:
            try:
                child.kill()
            except Exception:
                pass
        dt = max(time.time() - t0, 1e-6)
        write_state(state, status="stopped", frames=frames,
                    fps=round(frames / dt, 2), size=latest_len, pid=os.getpid())
    return 0


if __name__ == "__main__":
    sys.exit(main())
