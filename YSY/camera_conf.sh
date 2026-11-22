#!/bin/bash
# ============================================================
# 萤石云摄像头(排队区 queue)公共配置 —— 被 pull_stream/extract_frames/probe 引用
# 摄像头: 实验室摄像头(萤石云), EZVIZ/海康协议
# 实测(2026-11-15, 盒子 RK3568 ffprobe 4.2.7):
#   主码流 main   : H.264  1920x1080  25fps  + AAC 音频   <- 最优品质
#   子码流 sub    : HEVC    768x432   10fps  + AAC 音频
#   海康新格式101 : H.264  1920x1080  25fps  + AAC 音频 (与 main 等价)
# ============================================================
CAM_IP="192.168.31.108"
CAM_USER="admin"
CAM_PASS="QBKGWT"
CAM_PORT="554"

# 主码流(最优, 与 washcar config.json 的 queue 摄像头一致)
RTSP_MAIN="rtsp://${CAM_USER}:${CAM_PASS}@${CAM_IP}:${CAM_PORT}/h264/ch1/main/av_stream"
# 子码流(低清预览用)
RTSP_SUB="rtsp://${CAM_USER}:${CAM_PASS}@${CAM_IP}:${CAM_PORT}/h264/ch1/sub/av_stream"
# 海康新格式主码流(等价备选)
RTSP_MAIN_NEW="rtsp://${CAM_USER}:${CAM_PASS}@${CAM_IP}:${CAM_PORT}/Streaming/Channels/101"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
RTSP_OUT_DIR="${SCRIPT_DIR}/streams"     # 拉流录像输出
FRAME_OUT_DIR="${SCRIPT_DIR}/frames"     # 抽帧输出

# RTSP 通用参数: TCP 传输防花屏; stimeout 10s socket 读超时(ffmpeg4.2 的 rtsp -timeout 会进 listen 模式, 勿用)。
# 注意: ffmpeg 4.2 无 -rw_timeout 选项; 摄像头断流卡死时靠调用方的外层 timeout 兜底(脚本内已包)。
FF_RTSP_OPTS=(-rtsp_transport tcp -stimeout 10000000)
