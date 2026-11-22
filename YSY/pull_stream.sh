#!/bin/bash
# ============================================================
# 拉流录像: 主码流 1920x1080@25 H.264+AAC, 无转码直接封装(-c copy, 盒子CPU零负担)
# 用法:
#   ./pull_stream.sh                # 默认录 60 秒
#   ./pull_stream.sh 300            # 录 300 秒
#   ./pull_stream.sh 300 test01     # 指定输出名
#   ./pull_stream.sh 60 test01 sub  # 第三参数选码流: main(默认) | sub | new
# 产物: streams/<名字>.mp4
# ============================================================
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/camera_conf.sh"

DUR="${1:-60}"
NAME="${2:-main_$(date +%Y%m%d_%H%M%S)}"
WHICH="${3:-main}"

case "$WHICH" in
  main) URL="$RTSP_MAIN" ;;
  sub)  URL="$RTSP_SUB" ;;
  new)  URL="$RTSP_MAIN_NEW" ;;
  *)    echo "码流参数只能是 main | sub | new"; exit 1 ;;
esac

mkdir -p "$RTSP_OUT_DIR"
OUT="$RTSP_OUT_DIR/${NAME}.mp4"
echo "[拉流] $WHICH 码流 -> $OUT (时长 ${DUR}s)"
# 计时方式: timeout $DUR 发 SIGTERM, ffmpeg 优雅收尾写 moov(实测可靠)。
# 不用 -t: ffmpeg 4.2 的 -t 对 RTSP+copy 在低码率/静止画面下截断不可靠。
# -movflags +faststart: moov 前置, 断网下载/网页播放友好。
timeout "$DUR" ffmpeg -y "${FF_RTSP_OPTS[@]}" -i "$URL" -c copy -movflags +faststart "$OUT"
rc=$?

# 产物有效性以 ffprobe 为准(SIGTERM 优雅收尾也算成功)
dur=$(ffprobe -v error -show_entries format=duration -of csv=p=0 "$OUT" 2>/dev/null)
if [ -n "$dur" ] && [ "$(echo "$dur > 1" | bc 2>/dev/null || echo 0)" = "1" ]; then
  echo "[完成] 时长 ${dur%.*}s, $(du -h "$OUT" | cut -f1)  $OUT"
  echo "[参数] $(ffprobe -v error -select_streams v:0 -show_entries stream=codec_name,width,height,r_frame_rate -of csv=p=0 "$OUT")"
else
  echo "[失败] ffmpeg 退出码 $rc, 产物无效 (检查摄像头网络/凭据)"
  rm -f "$OUT"
fi
