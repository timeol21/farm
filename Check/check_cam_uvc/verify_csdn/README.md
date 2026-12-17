# verify_csdn — CSDN 四篇 RK 平台 UVC 文章的本板验证

本目录是**验证沙盒**，只放"照文章做一遍"的脚本与实测记录，**不参与取图生产链路**，
也不改动 `kernel-capture-mjpg/`、`kernel-capture-yuyv/`、`ffmpeg-cli/` 三个已有方法目录。

每篇文章一个子目录，各带 `run.sh`，可单独复跑：

```
verify_csdn/
├── 01_v4l2_debug/       文章A：RK3588 USB摄像头V4L2调试实战
├── 02_v4l2ctl_frames/   文章B：三种抓帧方法（v4l2-ctl / OpenCV / GStreamer）
├── 03_opencv_capture/   文章C：Qt+OpenCV 实时采集（只验证 UVC 部分）
└── 04_mpp_rga/          文章D：三路 30FPS + MPP + RGA
```

---

## 一、验证环境（实测，非文章假设）

| 项 | 本板实际 |
|---|---|
| SoC | **RK3568**（`/proc/device-tree/compatible` = `rockchip,rk3568-evb8-lp4-v10 rockchip,rk3568`），4 核 |
| 系统 | Ubuntu 20.04.6 LTS，内核 **5.10.226**，内存 7.6 GB，`/dev/shm` 3.8 GB |
| 相机 | **0c45:636d** Microdia USB 2.0 Camera（16MP、自动对焦），UVC 1.00 |
| USB | Bus 05 / Port 1，**480 Mbps**（USB2），4 个接口：video0、video1、2×audio |
| 节点 | `/dev/video0` 采集、`/dev/video1` Metadata、`/dev/media0` |
| 档位 | YUYV 最高 4656×3496@1fps；MJPG 最高 4656×3496@10/5fps，1280×720@30fps |
| uvcvideo 参数 | `clock / hwtimestamps / nodrop / quirks / timeout / trace`（**无 nbuffers**） |
| 现有配置 | **无** `/etc/modprobe.d/uvcvideo.conf`；**无** `/boot/extlinux/extlinux.conf` |
| 工具 | ffmpeg 4.2.7、GStreamer 1.16.3（含 rockchipmpp）、v4l2-ctl / v4l2-compliance、librga 2.1.0（API 1.10.1）、fuser/lsof |
| OpenCV | C++ 开发包 **4.2.0**（pkg-config）与 Python `cv2` **4.13.0**（pip）**是两套独立安装** |
| 权限 | 用户 `ztl` 已在 `video` 组，无需 sudo |

> 四篇文章全部以 RK3588 / 香橙派 5 为前提，本板是 **RK3568**。凡是依赖 RK3588 专属硬件
> （USB3 控制器、三路并发带宽、特定 dts 文件名）的论断，只能标"不可验证"或"结论方向可参考"。

---

## 二、文章A：RK3588 USB摄像头V4L2调试实战（`weixin_30872577`）

| # | 文章断言 | 本板结论 | 证据 |
|---|---|---|---|
| A-1a | `dmesg` 能看到 uvcvideo 枚举设备 | **成立** | `uvcvideo: Found UVC 1.00 device USB 2.0 Camera (0c45:636d)` |
| A-1b | 用 `v4l2-ctl --list-devices` 区分设备，比看 `/dev/video*` 可靠 | **成立** | 输出把 video0/video1/media0 归到同一 USB 相机下 |
| A-2 | 多节点里只有一个是采集，其余是元数据 | **成立** | video1 `--get-fmt-video` 失败，只有 Metadata Capture 能力 |
| A-3 | "UVC 默认只申请 2 个 buffer，推理至少要 3 个" | **不成立** | 本板直接 `--stream-mmap=6` 抓 6 帧成功（688 ms）；buffer 数由用户态 `REQBUFS` 指定，无"只能 2 个"的硬限制 |
| A-4 | "未同时开启 `VIDEOBUF2_VMALLOC` 时 `--stream-count=1` 会段错误" | **不成立** | 单帧抓取 rc=0、输出 88616 字节；本内核 `CONFIG_VIDEOBUF2_DMA_CONTIG=y` 与 `VMALLOC=y` 均已开，无段错误 |
| A-5a | 需要写 `/etc/modprobe.d/uvcvideo.conf` 才能取图 | **不成立** | 本板无该文件，取图正常 |
| A-5b | 用 `options uvcvideo ...` 调缓冲/超时 | **不成立** | 本内核 uvcvideo 只有 6 个参数，**没有 nbuffers**；文章给的参数名在本板不存在 |
| A-6 | 必须改设备树把该 USB 口 `phy-mode` 从 usb3 改 usb2 | **无需** | 相机已协商在 480 Mbps（USB2），不存在 USB3 枚举异常 |
| A-6b | 参数加在 `/boot/extlinux/extlinux.conf` | **不适用** | 本板无此文件（走 U-Boot + boot.scr） |
| A-7 | "`--list-formats-ext` 报的档位不一定真能出帧" | **部分成立**（见第三节修正） | 直接 `v4l2-ctl` 能抓到，但官方 `capture.c` 在 16MP YUYV 下常失败 |

**这篇里真正有用的三件事**：`v4l2-ctl --list-devices` 判归属、`--get-fmt-video` 判实际协商结果、
`--list-formats-ext` 摸档位。其余"改 dts / 改 modprobe / 补内核配置"在本板属于**无病吃药**。

---

## 三、文章B：三种抓帧方法（`weixin_29164843`）

三道管道在本板**全部跑通**，但每一条都有文章没提的缺陷：

| # | 方法 | 结果 | 关键实测 |
|---|---|---|---|
| B-1 | `v4l2-ctl` 抓 YUYV 裸帧 → ffmpeg 转 PNG | **成立** | 裸帧 **614400 字节 = 640×480×2**，与预期一致；转 PNG 成功 |
| B-2 | Python + OpenCV `VideoCapture` + MJPG | **成立** | 协商到 1280×720 MJPG，但**只有 17.4 fps**（非 30） |
| B-3 | GStreamer `v4l2src → videoconvert → pngenc` | **成立** | 产物 317028 字节，管道无报错 |
| B-4 | V4L2 独占：第二个进程打不开 | **成立** | 占用期间 `fuser` 报出 PID，第二进程打开失败 |
| B-5 | "1080p MJPG 单帧解码 8~12 ms" | **不成立** | 实测 **35.47 ms/帧**，约为文章所述 3 倍 |

**B-1 的坑（文章完全没提）**：按文章的写法只抓 1 帧，出来的 PNG **YAVG=42（严重欠曝）**。
原因是开流后自动曝光还没收敛。同一场景丢帧后再取，亮度回到 139.7。
也就是说文章的"方法一"能证明链路通，但**不能用来出可用图**。

---

## 四、文章C：Qt+OpenCV 实时采集（`weixin_42545503`，只验 UVC 部分）

Qt 安装与 UI 部分按需求不验（不属于 UVC 链路，且会改动大量系统包）。只验 OpenCV 采集：

| # | 断言 | 结论 | 实测 |
|---|---|---|---|
| C-0 | 需要 OpenCV 开发环境 | **成立** | C++ `pkg-config opencv4 = 4.2.0`；Python `cv2 = 4.13.0` |
| C-1 | 文章思路的 C++ 采集代码能编译 | **成立** | 52 KB 可执行，`-O2` 编译无警告 |
| C-2 | `VideoCapture` + MJPG 能采 | **成立** | 协商 1280×720 MJPG，**16.1 fps** |
| C-3 | Python 片段同样可用 | **成立** | **14.9 fps**，帧尺寸 1280×720×3 |
| C-4 | 文章未提：不丢帧直接读 | **成立（问题）** | 首帧 **YAVG 179.6**（过亮）；丢 10 帧后 **139.7** |

**两套 OpenCV 是隐藏风险**：C++ 链 4.2.0、Python 链 4.13.0，两者的 V4L2 后端与 MJPG 解码实现不同，
同一段参数在两边表现可能不一致。文章按"一个 OpenCV"写，照抄到本板会出现"Python 行、C++ 不行"的错觉。

---

## 五、文章D：三路 30FPS + MPP + RGA（`zqznbnb`）

| # | 断言 | 结论 | 实测 |
|---|---|---|---|
| D-0 | 需要 MPP 硬解/硬编 + librga | **成立** | `mppjpegdec`、`mpph264enc`、`mpph265enc` 均在；librga 2.1.0 |
| D-0b | GStreamer 侧有 rga 元素 | **无** | 本板 GStreamer 1.16.3 无 `rga` 元素，RGA 只能走 C 接口 `imcvtcolor`（与文章代码路径一致） |
| D-1 | 采集侧能稳 30 fps，驱动不是瓶颈 | **方向成立，数值未达** | 1280×720 300 帧 **18.10 fps**；640×480 300 帧 **18.84 fps** —— 与分辨率无关，说明瓶颈在**相机输出**（室内弱光长曝光），不在 V4L2/驱动 |
| D-2 | GStreamer 管线约 28 fps | **同量级** | 150 帧 / 8.34 s ≈ **18.0 fps**（`fpsdisplaysink` 在 `text-overlay=false` 时不打印 average，需按时长反算） |
| D-3 | MJPEG 直存 AVI 可保持帧率、CPU 极低 | **成立** | 150 帧 / 13 MB，`codec=mjpeg 1280×720 30/1` |
| D-4 | 加 `videoconvert` 后三路掉帧、CPU 暴涨 | **成立且更严重** | 150 帧耗时 **36.98 s ≈ 4.1 fps**（D-3 同帧数只需数秒），瓶颈确在软件色彩转换 |
| D-5 | NV16 直接送 `mpph264enc` 会颜色/尺寸错，不能直接用 | **成立** | 本板直接 **SIGSEGV 崩溃**（rc=124），并残留进程占住 `/dev/video0`，必须 `kill -9` 才能恢复 |
| D-6 | 最终方案：RGA `imcvtcolor` 做 NV16→NV12 | **编译通过，运行把板卡挂死** | `imcvtcolor(NV16→NV12)` 编译 OK（librga 2.1.0），但一执行系统即失联（两次，均需断电重启）。详见第九节 |
| D-7 | 三路并行 60 秒 1800 帧 | **不可验证** | 本板只接 1 台相机，且单口 USB2 |

**D-5 的额外发现**：`mpph264enc` 的 sink caps 里**确实列了 NV16**，看起来"能吃"，
但真送进去直接段错误。这说明**caps 列表不能当作能力证明**，必须实跑。文章"不能直接用"的结论是对的。

---

## 六、必须修正的三条既有认知（本次验证的直接产物）

**1）"16MP YUYV 物理不可行"是错的。**
本次实测（`v4l2-ctl`，未改动任何代码）：

| 帧数 | 耗时 | 输出体积 |
|---|---|---|
| 1 帧 | 7.36 ~ 8.48 s | 32 554 752 B（= 4656×3496×2） |
| 3 帧 | 12.19 s | 97 664 256 B |
| 6 帧 | 15.29 s | 195 328 512 B |

即 16MP YUYV **能抓**，速率约 0.4~1 fps，带宽约 13 MB/s，在 USB2 承载范围内。
之前判"取不到帧"的真因是 `kernel-capture-yuyv/src/capture.c` 的 **`select()` 超时只有 8 秒**
（源码第 189 行 `tv.tv_sec = 8`），而 16MP 首帧延迟 7~10 秒，正好打平：

```
capture -f  -s 4656x3496 -c 1  →  run1 rc=0 7474ms / run2 rc=1 select timeout / run3 rc=1 select timeout
capture     -s 4656x3496 -c 1  →  三次全部 select timeout
```

这属于**我们自己的超时参数太紧**，不是相机或 USB 的问题。修法只有两条：把超时抬到 20 s，
或在高分辨率走 `v4l2-ctl`/`ffmpeg`（它们内部会重试 `EAGAIN`，不会一次 8 秒就放弃）。

**2）这台相机在室内光照下只有约 18 fps，不是 30 fps。**
1280×720 与 640×480 都是 18~19 fps，与像素量无关 → 指向自动曝光把帧间隔拉到约 55 ms。
文章 30 fps 的前提是光照充足。要在本板复现 30 fps，需要补光或固定短曝光，本次未做（会改相机状态）。

**3）所有"打开就取一帧"的写法都会拿到欠曝帧。**
A-7/B-1/C-4 三次独立验证都指向同一件事：首帧 YAVG 42（暗）或 179.6（亮），收敛后才是 139~140。
文章 B、C 的示例代码都缺"丢帧/选帧"这一步。

---

## 七、复现方式

```bash
cd /home/ztl/program/Check/check_cam_uvc/verify_csdn

./01_v4l2_debug/run.sh        # 文章A：驱动/节点/buffer/参数
./02_v4l2ctl_frames/run.sh    # 文章B：三种抓帧 + 解码开销
./03_opencv_capture/run.sh    # 文章C：OpenCV 采集（C++ 与 Python 两路）
./04_mpp_rga/run.sh           # 文章D：采集帧率 / AVI / H.264 / RGA
```

目录分工（2026-12-09 整理）：

- `out/` —— **文本证据**：每篇文章的命令回显、`summary.txt`、`dmesg_uvc.txt`、编译/运行日志。可重跑再生成。
- `photo/` —— **成品图**：该文章实际抓到的帧（`b1_frame.png`、`b_1080p.jpg`、`c2_cpp.jpg`、`d3.avi`、`d4.mp4` 等），供直接目检。

脚本自带前置检查：**设备被占用时直接退出**，不会给出假的失败结论。

---

## 八、边界与未完成

- **D-6（RGA `imcvtcolor`）未能完成**：编译通过，但一执行系统即失联（见第九节）。待改用 dma-buf 缓冲重试。
- **D-7 三路并发不可验证**：需要第二、三台相机 + 独立供电 Hub。
- **30 fps 未复现**：与光照相关，需在补光或手动固定曝光下另测（会写入相机控制项，须先征得同意）。
- 本目录脚本**只读探测 + 单帧抓取**，未改动内核、设备树、modprobe 配置与任何已有方法目录。

---

## 九、D-5 / D-6 的稳定性问题（重要，不是脚本 bug）

两条路径都在"MPP/RGA 图形子系统"内，本板均以**系统级故障**收场：

| 步骤 | 现象 | 后果 |
|---|---|---|
| D-5：`NV16 → mpph264enc`（跳过 videoconvert） | `gst-launch` 打印 `Caught SIGSEGV`，随后进程不退出 | 进程持住 `/dev/video0`，必须 `kill -9` 才能再开相机 |
| D-6：`imcvtcolor(NV16 → NV12)`（虚拟地址缓冲） | 程序启动后无任何输出，**整机失联**（SSH/ICMP 全无） | 需断电重启，非进程级崩溃 |

D-6 两次尝试（22:57 前一次、23:20 后一次）都导致整机不可达，第二次重启后 `uptime` 仅 1 分钟。
因此**当前不能把 librga 2.1.0 的这个用法当作可用方案**。

**2026-12-06 更新：按需求方要求，D-6 已停止验证。** `src/rga_convert.cpp` 保留（日后换板/换库可复用），
`run.sh` 里 D-6 段落改为默认跳过，只有显式 `RUN_D6=1 ./run.sh` 才会执行。板端已删除编译产物。

下一轮改进方向（保留作技术备忘，当前不执行）：

1. 缓冲区改为 **dma-buf 分配**（`imalloc`/`importbuffer`），不用 `std::vector` 的虚拟地址；
2. 先用 **640×480** 小尺寸试，成功后再抬到 1280×720；
3. 加 `sync=0` + 显式 `imsync()`，避免无限等待；
4. 如果要接近文章原样，应改用 **dma-buf + `videoconvert` 替代品**，而不是直接用旧版 im2d 的虚拟地址接口。



---

## 十、单张出图：16MP 与 8MP 同视场实测（2026-12-06）

需求方目标已明确为"**只要一张清晰照片，不要视频**"。据此各拍一张，同一物理视场对比：

| 项 | 16MP 档 | 8MP 档 |
|---|---|---|
| 分辨率 | 4656×3496 | 3264×2448 |
| 体积 | 1252 KB | 777 KB |
| 比特/像素 | 0.63 | 0.80 |
| 相机 JPEG 质量（DQT 推算） | **≈ Q64** | **≈ Q82** |
| 全帧亮度 YAVG | 131.4 | 132.3 |
| 全帧锐度 sobel | 17.80 | 17.84 |
| **同视场裁切锐度**（同为 800×600） | **26.11** | **25.40** |
| 16MP 先降到 8MP 再同视场裁切 | 25.75 | — |
| 耗时 | 97 s（含 3 次重试，仍只到 17.8） | 22.5 s |
| 对焦是否锁定 | **未达 26 门槛**（交付软片） | 未达 26 门槛 |

**读数**：同视场、同显示尺寸下，16MP 只比 8MP 多 **2.8%** 的边缘能量；
把 16MP 降到 8MP 再比，差距缩到 1.4%。这与 12-03 的往返实验一致（16MP→8MP→16MP 只掉 8.7%）。
原因是相机在 16MP 档把 JPEG 量化表粗了一倍（Q82→Q64），多出来的像素被更强的压缩吃掉了。

**同视场裁切样张**：`samples_20261206/c16.jpg`、`c8.jpg`、`c16d.jpg`；原图 `s16.jpg`、`s8.jpg`。
目检两者几乎无法区分，螺钉十字槽、齿纹、金属边缘的清晰度同级。
