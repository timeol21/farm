#!/bin/sh
# grab_2MP.sh — 方法②（YUYV → ffmpeg 编码）2MP 取图：1920×1080
#
# 适用：2MP 定焦相机。这是三条路线里**单像素最干净**的一条：
#   相机出未压缩 YUYV（每帧 3.95 MB），板上用 ffmpeg -q:v 2 编码一次，
#   全程只有这一次有损，且源头无压缩。
#
# 输出：photo/<YYYYMMDD_HH>/<时间戳>_yuyv.jpg
# 耗时：约 10 s（抓 24 帧裸帧 + 逐帧测亮度挑帧 + 编码）
#
# 用法：
#   ./grab_2MP.sh                       # 默认 1920×1080
#   ./grab_2MP.sh --quality 1           # 编码质量更高（体积更大）
#   ./grab_2MP.sh --out /tmp/a.jpg      # 指定输出
#   ./grab_2MP.sh --count 12            # 少抓几帧（快，但曝光可能没收敛）
#
# 其余参数原样传给 ./grab.sh（--dev / --count / --quality / --target-luma / --out …）

set -u
HERE="$(cd "$(dirname "$0")" && pwd)"

exec "$HERE/grab.sh" --width 1920 --height 1080 --count 24 "$@"
