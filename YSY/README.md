# YSY 摄像头拉流与帧提取工具

盒子 RK3568 (192.168.3.105) 上对萤石云摄像头 192.168.31.108 的拉流操作集。
盒子自带 ffmpeg 4.2.7 (/usr/bin/ffmpeg)，无需额外安装。

## 摄像头信息

| 项目 | 值 |
|---|---|
| 名称 | 实验室摄像头(萤石云)，washcar 里的排队区 queue |
| IP | 192.168.31.108 |
| 用户名 | admin |
| 密码 | QBKGWT |
| RTSP 端口 | 554 |

## 实测流参数 (2026-11-15, 本盒 ffprobe 探测)

| 码流 | URL 路径 | 编码 | 分辨率 | 帧率 | 用途 |
|---|---|---|---|---|---|
| **主码流(最优)** | `/h264/ch1/main/av_stream` | H.264 | **1920x1080** | **25fps** | 录像/抽帧/AI |
| 子码流 | `/h264/ch1/sub/av_stream` | HEVC | 768x432 | 10fps | 低清预览 |
| 海康新格式 | `/Streaming/Channels/101` | H.264 | 1920x1080 | 25fps | 与 main 等价 |

均有 AAC 音频。**拉流统一用 RTSP over TCP**（脚本已固定，UDP 跨双 NAT 打不通）。
**GOP**: 实测平均 **97 帧/I 帧 ≈ 3.9 秒一个关键帧**。

## 用法

```bash
cd /home/ztl/program/YSY

# 参数探测(对比三路流)
./probe_camera.sh

# 拉流录像(主码流 1080p, -c copy 无转码)
./pull_stream.sh              # 默认录 60 秒 -> streams/main_<时间戳>.mp4
./pull_stream.sh 300 test01   # 录 300 秒, 自定义输出名
./pull_stream.sh 60 t01 sub   # 第三参数选码流: main(默认) | sub | new

# 统计 I 帧(关键帧)数量 —— 不解码, 读包级 flags, 快
./count_iframes.sh streams/camera01.mp4   # 统计已录文件
./count_iframes.sh --live 20              # 实时拉流统计 20 秒

# 帧提取(1080p 高质量 JPG) —— 第 4 参数选模式: all(默认, 按间隔) | i(只抽 I 帧)
./extract_frames.sh 5                     # all 模式: 每 5 秒一张 -> frames/frames_<时间戳>/
./extract_frames.sh 1 cam01 100           # 每 1 秒一张, 最多 100 张(自动停)
./extract_frames.sh 0 gop 50 i            # I 帧模式: 只抽关键帧, 最多 50 张
./extract_frames.sh -1                    # 单帧模式: 只抓一张
```

### I 帧模式说明

- `i` 模式用解码器 `skip_frame nokey` 只解码关键帧，CPU 占用比 all 模式低；
  张数由摄像头 GOP 决定（实测 ~3.9 秒一张），`间隔秒` 参数在 i 模式下无效。
- `i` 模式建议始终设置 `最大张数`，否则会一直抽到手动 Ctrl+C。
- all 模式按帧时间戳间隔抽帧，间隔可为小数（0.5 = 每半秒一张）。

## 产物目录

- `streams/`   拉流录像 mp4
- `frames/`    抽帧 JPG（1080p 一张约 140KB 静止场景）

## 注意事项（2026-11-15 实测）

1. **计时方式**：录像用 `timeout $DUR` 发 SIGTERM 让 ffmpeg 优雅收尾写 moov（实测可靠）。
   ffmpeg 4.2 的 `-t` 参数对 RTSP+copy 在画面静止/低码率时截断不可靠，勿用；rtsp 的
   `-timeout` 会进入监听模式（报 Unable to open RTSP for listening），也勿用，超时用 `-stimeout`。
2. **传输协议**：必须 TCP。盒子(3 网段)到摄像头(31 网段)跨两台路由器，UDP 媒体流跨
   双 NAT 打不通，会黑屏卡死。
3. **I 帧抽取必须加 `-vsync 0`**：I 帧间隔(GOP 97 帧)与输出 25fps 栅格对不齐，
   默认 cfr 模式会把 I 帧全部 drop（frame=0），passthrough 模式才能正常出图（实测踩坑）。
4. **码率波动**：画面静止时 H.264 码率极低（实测 1080p25 静止场景 ~100kbps），录像文件
   忽大忽小属正常；拉流速度偶发波动（实测 0.2x~1x），脚本已用外层 timeout + 产物
   ffprobe 验证兜底，断流时产物会被识别为无效并删除。
5. **链路建议**：当前跨网段链路（3 路由→31 路由）偶发吞吐波动；现场部署建议摄像头
   与盒子同网段有线直连，实时性最好（项目 washcar 的 VideoCapture 也是这么用的：
   libav* API + rtsp_transport=tcp + stimeout=5s）。
6. 拉流用 `-c copy` 直接封装不转码，RK3568 CPU 几乎无负担；如需转码（缩放/换编码）
   再去掉 copy，注意 1080p 软转码 CPU 会打满。
7. 盒子重启后脚本仍在（本目录在 /home/ztl 下持久）。
