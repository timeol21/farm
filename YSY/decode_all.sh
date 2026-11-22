#!/bin/bash
# 全帧解码 streams/scene/ 下所有视频 -> frames/scene/<视频名前12位>/
cd /home/ztl/program/YSY
for f in streams/scene/*.mp4; do
  base=$(basename "$f" .mp4)
  short="${base:0:12}"
  mkdir -p "frames/scene/$short"
  echo "[解码] $f -> frames/scene/$short/"
  ffmpeg -y -i "$f" -an -q:v 2 "frames/scene/$short/frame_%05d.jpg" > "/tmp/decode_$short.log" 2>&1
  echo "[完成] $short: $(ls frames/scene/$short | wc -l) 张"
done
echo DECODE_DONE
