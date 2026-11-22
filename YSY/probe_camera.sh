#!/bin/bash
# ============================================================
# 摄像头流参数探测: 对比主/子/海康新格式三路流的编码/分辨率/帧率
# 用法: ./probe_camera.sh
# ============================================================
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/camera_conf.sh"

probe() {
  local label="$1" url="$2"
  echo "===== $label ====="
  echo "  URL: $url"
  timeout 30 ffprobe -v error "${FF_RTSP_OPTS[@]}" \
    -analyzeduration 5000000 -probesize 5M \
    -show_entries stream=codec_name,codec_type,width,height,r_frame_rate \
    -of default=noprint_wrappers=1 "$url" 2>&1 | sed 's/^/  /'
}

probe "主码流 main (最优)"   "$RTSP_MAIN"
probe "子码流 sub (预览)"    "$RTSP_SUB"
probe "海康新格式 101 (等价)" "$RTSP_MAIN_NEW"
