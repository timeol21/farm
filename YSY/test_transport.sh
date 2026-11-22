#!/bin/bash
# 拉流速度对比测试: 主/子码流 copy 模式, 各 8 秒目标
source /home/ztl/program/YSY/camera_conf.sh
cd /home/ztl/program/YSY
pkill -9 -f '[f]fmpeg' 2>/dev/null
sleep 1

echo "===== MAIN copy 目标8秒 ====="
S=$(date +%s)
timeout 40 ffmpeg -y "${FF_RTSP_OPTS[@]}" -t 8 -i "$RTSP_MAIN" -c copy /tmp/main_test.mp4 > /tmp/main.log 2>&1
E=$(date +%s)
echo "墙钟 $((E-S))s; speed: $(grep -oE 'speed=[0-9.]+x' /tmp/main.log | tail -1)"
echo "duration: $(ffprobe -v error -show_entries format=duration -of csv=p=0 /tmp/main_test.mp4 2>/dev/null)"

echo "===== SUB copy 目标8秒 ====="
S=$(date +%s)
timeout 40 ffmpeg -y "${FF_RTSP_OPTS[@]}" -t 8 -i "$RTSP_SUB" -c copy /tmp/sub_test.mp4 > /tmp/sub.log 2>&1
E=$(date +%s)
echo "墙钟 $((E-S))s; speed: $(grep -oE 'speed=[0-9.]+x' /tmp/sub.log | tail -1)"
echo "duration: $(ffprobe -v error -show_entries format=duration -of csv=p=0 /tmp/sub_test.mp4 2>/dev/null)"

echo "===== ALL_DONE ====="
