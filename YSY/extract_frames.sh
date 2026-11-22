#!/bin/bash
# ============================================================
# 帧提取: 从主码流抽帧存 JPG, 支持两种模式
# 用法:
#   ./extract_frames.sh <间隔秒> [输出名] [最大张数] [模式]
#     模式 all (默认): 按间隔秒抽帧(所有帧都可能被抽到), 间隔秒可为小数(0.5=每半秒一张)
#     模式 i         : 只抽 I 帧(关键帧) —— 解码器 skip_frame nokey, 每个 GOP 出一张,
#                      忽略间隔秒, CPU 占用最低; GOP 间隔可用 ./count_iframes.sh 查看
#   ./extract_frames.sh -1                # 只抓一张(单帧模式)
# 示例:
#   ./extract_frames.sh 5                 # 每 5 秒一张(所有帧), 存 frames/frames_<时间戳>/
#   ./extract_frames.sh 1 cam01 100       # 每 1 秒一张, 最多 100 张
#   ./extract_frames.sh 0 gop 50 i        # 只抽 I 帧, 最多 50 张
#   ./extract_frames.sh -1                # 单帧
# 产物: frames/<输出名>/frame_00001.jpg ... (1080p, -q:v 2 高质量)
# ============================================================
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/camera_conf.sh"

INTERVAL="${1:-5}"
NAME="${2:-frames_$(date +%Y%m%d_%H%M%S)}"
LIMIT="${3:-0}"      # 最多抽几张, 0=不限制 (I 模式下强烈建议设置, 否则会一直抽到手动停止)
MODE="${4:-all}"     # all=按间隔抽帧 | i=只抽 I 帧

mkdir -p "$FRAME_OUT_DIR/$NAME"
OUTPFX="$FRAME_OUT_DIR/$NAME/frame"

if [ "$INTERVAL" = "-1" ]; then
  # 单帧模式
  ffmpeg -y "${FF_RTSP_OPTS[@]}" -i "$RTSP_MAIN" -frames:v 1 -q:v 2 "${OUTPFX}.jpg" > /dev/null 2>&1
elif [ "$MODE" = "i" ]; then
  # 只抽 I 帧: skip_frame nokey 让解码器跳过非关键帧解码, 每个关键帧输出一张 JPG
  # -vsync 0 必须加: I 帧间隔(GOP)与 25fps 栅格对不齐, 默认 cfr 会把 I 帧全部 drop
  echo "[抽帧] 模式=只抽I帧 (GOP 间隔决定张数) -> $FRAME_OUT_DIR/$NAME/"
  CMD=(ffmpeg -y "${FF_RTSP_OPTS[@]}" -an -skip_frame nokey -vsync 0 -i "$RTSP_MAIN" -q:v 2)
  if [ "$LIMIT" != "0" ]; then
    CMD+=(-frames:v "$LIMIT")   # 注意: 输出选项必须放在输出文件名之前
  fi
  CMD+=("${OUTPFX}_%05d.jpg")
  "${CMD[@]}"
else
  # 按间隔抽帧(所有帧): fps 滤镜按输入帧时间戳每 INTERVAL 秒输出一张
  echo "[抽帧] 模式=all, 间隔 ${INTERVAL}s -> $FRAME_OUT_DIR/$NAME/"
  CMD=(ffmpeg -y "${FF_RTSP_OPTS[@]}" -i "$RTSP_MAIN" -vf "fps=1/${INTERVAL}" -q:v 2)
  if [ "$LIMIT" != "0" ]; then
    CMD+=(-frames:v "$LIMIT")
  fi
  CMD+=("${OUTPFX}_%05d.jpg")
  "${CMD[@]}"
fi

n=$(ls "$FRAME_OUT_DIR/$NAME"/frame*.jpg 2>/dev/null | wc -l)
if [ "$n" -gt 0 ]; then
  echo "[完成] 共 $n 张, 目录: $FRAME_OUT_DIR/$NAME"
  ls -lh "$FRAME_OUT_DIR/$NAME" | head -3
else
  echo "[失败] 没有产生帧 (检查网络/凭据; I 模式下 GOP 间隔可能较长, 多等一会)"
fi
