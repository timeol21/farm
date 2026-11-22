#!/bin/bash
# ============================================================
# 统计视频文件或实时流中的 I 帧(关键帧)数量与 GOP 间隔
# 用法:
#   ./count_iframes.sh <视频文件>          # 统计已录文件, 如 streams/camera01.mp4
#   ./count_iframes.sh --live [秒=20]      # 实时拉主码流统计 N 秒内的帧
# 原理: ffprobe -show_packets 读包级 flags(K=keyframe), 不解码, 速度快
# ============================================================
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/camera_conf.sh"

PK=/tmp/iframes_pk.csv
if [ "$1" = "--live" ]; then
  DUR="${2:-20}"
  echo "[实时统计] 主码流 $RTSP_MAIN  (${DUR}s)"
  timeout $((DUR + 10)) ffprobe -v error "${FF_RTSP_OPTS[@]}" \
    -select_streams v:0 -show_packets -show_entries packet=flags \
    -of csv=p=0 "$RTSP_MAIN" > "$PK" 2>/dev/null
else
  F="$1"
  if [ -z "$F" ] || [ ! -f "$F" ]; then
    echo "用法: ./count_iframes.sh <视频文件> | ./count_iframes.sh --live [秒]"
    exit 1
  fi
  echo "[文件统计] $F"
  ffprobe -v error -select_streams v:0 -show_packets -show_entries packet=flags \
    -of csv=p=0 "$F" > "$PK" 2>/dev/null
fi

TOTAL=$(wc -l < "$PK")
IFRAME=$(grep -c '^K' "$PK")
PFRAME=$((TOTAL - IFRAME))

if [ "$TOTAL" -eq 0 ]; then
  echo "[失败] 没有读到视频包 (网络/文件问题)"
  rm -f "$PK"
  exit 1
fi

echo "-----------------------------"
echo "  视频总帧数(包) : $TOTAL"
echo "  I 帧(关键帧)   : $IFRAME"
echo "  P/B 帧(非关键) : $PFRAME"
if [ "$IFRAME" -gt 0 ]; then
  echo "  平均 GOP 间隔  : $((TOTAL / IFRAME)) 帧/I帧"
fi
echo "-----------------------------"
rm -f "$PK"
