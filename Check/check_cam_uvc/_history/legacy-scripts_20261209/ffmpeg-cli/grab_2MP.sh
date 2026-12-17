#!/bin/sh
# grab_2MP.sh — 方法③（纯 ffmpeg 命令，零编译）2MP 取图
#
# 适用：2MP 定焦相机。零编译、零依赖（板上 ffmpeg 4.2.7 自带 v4l2 输入）。
# 做法：ffmpeg 读 v4l2 → `-c:v copy` 不重编码 → 等 3 秒让自动曝光收敛 → 取末帧。
#
# 输出：photo/<YYYYMMDD_HH>/<时间戳>_ffmpeg.jpg
# 耗时：约 4~5 s
#
# 用法：
#   ./grab_2MP.sh                     # 默认 1920×1080，等 3 秒
#   ./grab_2MP.sh --seconds 4         # 偏亮/偏暗时加长
#   ./grab_2MP.sh --out /tmp/a.jpg
#
# 其余参数原样传给 ./grab_once.sh（--dev / --seconds / --out …）

set -u
HERE="$(cd "$(dirname "$0")" && pwd)"

exec "$HERE/grab_once.sh" --width 1920 --height 1080 --seconds 3 "$@"
