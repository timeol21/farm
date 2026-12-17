#!/bin/sh
# grab_2MP.sh — 方法①（MJPG 零转码）2MP 取图：1920×1080，抓 60 帧按亮度挑
#
# 适用：2MP 定焦相机（如 Sonix 0c45:636b）。
# 输出：相机原始 JPEG 字节（按 SOI/EOI 切帧，不重编码），落 photo/<YYYYMMDD_HH>/
#
# 为什么按亮度挑：定焦相机没有对焦收敛问题，唯一变量是自动曝光。
#   开流后前 20 多帧偏亮甚至全白（实测帧1 YAVG 236 → 帧24 133），
#   抓 60 帧（约 3 秒）挑最接近 140 的那帧。
#
# 用法：
#   ./grab_2MP.sh                      # 默认
#   ./grab_2MP.sh --out /tmp/a.jpg     # 指定输出
#   ./grab_2MP.sh --target-luma 120    # 现场偏暗时调低目标
#   ./grab_2MP.sh --no-auto-exposure --count 2   # 最快（约 1 秒）
#
# 其余参数原样传给 ./grab.sh（--dev / --count / --target-luma / --out …）
#
# 注意：相机若是 16MP 自动对焦机型，请用同目录的 grab_16MP.sh，
#       本脚本按亮度挑帧会挑到"曝光正好、对焦没完成"的软片。

set -u
HERE="$(cd "$(dirname "$0")" && pwd)"

exec "$HERE/grab.sh" --width 1920 --height 1080 --count 60 --pick luma "$@"
