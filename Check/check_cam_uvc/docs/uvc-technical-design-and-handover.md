# UVC 摄像头技术方案与交接文档

> **给接手的 AI / 工程师：先读这一节，再读全文。**
>
> 本文档是 UVC 摄像头接入工作的**唯一事实来源**。它记录了：设备实测参数、四个候选技术方案的对比与选型推理、已写代码的细节与位置、板端已部署内容、测试记录、未决事项，以及接入主工程的设计。
>
> 阅读顺序建议：第 1 节（现状）→ 第 2 节（设备）→ 第 5 节（方案）→ 第 8 节（已有代码）→ 第 9 节（部署位置）→ 第 11 节（待办集成）。
>
> **重要边界**：本文件夹（`G:\Check\check_cam_uvc`）只放 UVC 相关文档。PTC 串口相机的代码在 `check_cam_1125`、`check_test.old.1125/1128`、`pctest`，两者**协议完全不同**，不要混用。

> ## ⚠ 路径变更说明（2026-12-01 目录重构）
>
> 本文档正文写于 2026-11-29 ~ 11-30。2026-12-01 把 `check_cam/` 重构为 `check_cam_uvc/`，
> 并按"取图方法"拆成四个自包含目录。**正文里的命令与路径已同步更新**，对应关系：
>
> | 旧 | 新 |
> |---|---|
> | `check_cam/` | `check_cam_uvc/` |
> | `capture_uvc/grab_uvc.sh` | `kernel-capture-yuyv/grab.sh` |
> | `capture_uvc/grab_mjpg.sh` | `kernel-capture-mjpg/grab.sh` |
> | `capture_uvc/src/`、`src_mjpg/` | `kernel-capture-yuyv/src/`、`kernel-capture-mjpg/src/` |
> | `capture_uvc/patches/0001,0003` | `kernel-capture-yuyv/patches/` |
> | `capture_uvc/patches/0002,0004` | `kernel-capture-mjpg/patches/` |
> | `capture_uvc/PROVENANCE.md` | `kernel-capture-*/docs/sources-and-patches.md` |
> | `capture_uvc/README.md` | `kernel-capture-*/docs/user-guide.md` |
> | `check_cam_uvc/`（诊断工具） | `v4l2-tool/`，二进制 `build/v4l2-tool` |
> | `capture_uvc.old.1129/` | `_history/grab_uvc-20261129.sh`（只留证据） |
>
> **2026-12-01 补充：自写工具 `v4l2-tool` 已下线并从目录中删除。**
> 理由：它是 AI 自己写的 C++，没有官方出处，与"实现必须有来源依据"的口径冲突；
> 而它提供的两项能力都有官方替代：
>
> | 原来用 `v4l2-tool` | 现在用（都是官方工具） |
> |---|---|
> | `--list`（枚举格式/分辨率） | `ffmpeg -hide_banner -f v4l2 -list_formats all -i /dev/video0` |
> | `--ctrl`（只读枚举控制项） | `v4l2-ctl --list-ctrls`（需 `sudo apt install v4l-utils`，当前板端未装） |
> | 不带参数抓一张 | `ffmpeg-cli/grab_once.sh`（`-c:v copy`，零转码） |
>
> 因此**本文中所有 `v4l2-tool ...` 的命令行示例均已作废**，第 8 章降级为历史记录。
> 现状请看 `README.md` 与三个方法目录下的 `docs/`。
>
> **第 8 节的 md5 / 字节数清单是重构前的记录**（`main.cpp`、`CMakeLists.txt`、`build.sh`
> 在重构中都改过），仅作追溯用，不要拿它校验现在的文件。
> 当前结构、当前命令请以 `README.md` 与各方法目录的 `docs/` 为准。

---

## 1. 现状摘要

| 项 | 状态 |
|---|---|
| 板端 UVC 支持 | ✅ 内核 `CONFIG_USB_VIDEO_CLASS=y`，免驱，插上即出 `/dev/videoN` |
| 已插入相机 | ✅ 实测可用：Sonix `0c45:636b`，1080p，UVC 1.00 |
| 参数检测 | ✅ 完成（格式、分辨率、帧率、双节点性质、USB 描述符） |
| 性能实测 | ✅ 完成（4 种抓图方式、5 种输出格式的耗时与体积） |
| 抓拍工具 | ✅ 已写并双端编译验证：自写工具 v4l2-tool（原生 V4L2，零依赖）。**2026-11-29 起降级为诊断工具**，正式采集改走路线 X（见第 16 节） |
| 官方来源抓拍（路线 X） | ✅ 已定案并交付：内核官方 `capture.c`（v5.10，常量补丁 + `-s WxH`）+ coreutils + `ffmpeg -q:v 2`，位于 `G:\Check\check_cam_uvc/`；板端已部署并实测 |
| 图像质量结论 | ✅ 「要清晰必须用 YUYV，不能用相机自带的 MJPG」已用数据证明 |
| 接入主工程 1128 | ❌ **未实施**，设计方案见第 11 节，等用户决策 |
| 800 万 Q8S 相机 | ❌ 未上板验证，规格来自商品页（见 2.3） |

**一句话技术结论**：Linux 上取 UVC 相机图像，最底层、最通用、最无版本风险的方式是**直接调用 V4L2 ioctl**（`/dev/video0` + `linux/videodev2.h`），采用「开流 → 丢帧 → 取一帧 → `STREAMOFF` → `close`」的单帧模式，拍完立即释放设备。要清晰度就用 **YUYV 原始帧 + libjpeg 编码（q=2）**，不要用相机自带的 MJPG。

---

## 2. 硬件与设备

### 2.1 板端环境（已实测）

| 项 | 值 |
|---|---|
| 主机名 | `RK356X` |
| 地址 / 账号 | `192.168.3.126` / `ztl` / `123456`（本文件含登录信息，勿外传） |
| 系统 | Ubuntu **20.04.6 LTS (Focal Fossa)** |
| 内核 | **5.10.226** aarch64（`#183 SMP Thu Sep 25 09:50:42 CST 2025`） |
| UVC 驱动 | `CONFIG_USB_VIDEO_CLASS=y`（**编进内核，非模块**，无需 `modprobe`） |
| 磁盘 | `/` 57G，已用 45G，剩 9.5G |

关键含义：**不需要移植驱动、不需要装固件、不需要交叉编译任何东西**。插上就是 `/dev/video0`。

### 2.2 已插入并实测的相机（Sonix 1080p）

| 项 | 值 | 证据来源 |
|---|---|---|
| VID:PID | `0c45:636b` | `lsusb` / sysfs |
| 厂商（sysfs） | `Sonix Technology Co., Ltd.`（松翰） | `/sys/bus/usb/devices/2-1.1/manufacturer` |
| 产品名 | `USB 2.0 Camera` | 同上 `product` |
| 序列号 | `SN0001` | 同上 `serial` |
| 协议 | **UVC 1.00** | `dmesg`: `uvcvideo: Found UVC 1.00 device USB 2.0 Camera (0c45:636b)` |
| USB 版本 / 速率 | USB 2.00 / **480 Mbps**（High-Speed） | sysfs `version` / `speed` |
| 取电 | 500 mA | sysfs `bMaxPower` |
| 接口数 | **4 个** | sysfs `bNumInterfaces` |
| 视频节点 | `/dev/video0`（采集）、`/dev/video1`（元数据） | 见第 4 节 |

**USB 接口构成**（`bInterfaceClass/SubClass/Protocol`）：

| 接口 | Class/Sub/Proto | 含义 |
|---|---|---|
| `2-1.1:1.0` | `0e/01/00` | Video Control（UVC 控制） |
| `2-1.1:1.1` | `0e/02/00` | Video Streaming（UVC 图像流） |
| `2-1.1:1.2` | `01/01/00` | Audio Control → **这台相机带麦克风** |
| `2-1.1:1.3` | `01/02/00` | Audio Streaming |

> `lsusb` 里显示的名字是 `Microdia USB 2.0 Hub`，那是 `usb.ids` 数据库对 `0c45` 厂商的旧称呼，**不可信**。以 sysfs 的 `manufacturer`/`product` 为准。
>
> `dmesg` 里的 `usb 2-1.1: 3:1: cannot get freq at ep 0x84` 是**音频端点**的提示（接口 3 = AudioStreaming），与取图无关，可忽略。

**支持的格式与分辨率**（`VIDIOC_ENUM_FMT` + `ENUM_FRAMESIZES` + `ENUM_FRAMEINTERVALS` 实测）：

MJPG（`Motion-JPEG`），13 档，全部支持 30/25/20/15/10/5 fps：

```
1920x1080  1280x960  1280x720  1024x576  960x540  848x480  800x600
640x480    640x360   352x288   320x240   176x144  160x120
```

YUYV（`YUYV 4:2:2`），同样 13 档尺寸，但帧率受带宽限制：

| 分辨率 | 最高帧率 |
|---|---|
| 1920×1080 | 5 fps |
| 1280×960 | 5 fps |
| 1280×720 / 1024×576 / 960×540 / 848×480 / 800×600 | 10 fps |
| 640×480 及以下 | 25 fps |

> 枚举结果里 1920×1080 出现两次，是该设备描述符的重复项，不影响使用。
>
> **最大分辨率 1920×1080（约 200 万像素）**，不是 800 万。这点必须记住，见 2.3。

### 2.3 另一台相机（未上板，仅商品页规格）

用户另购**杰锐微通 Q8S**，参数来自商品详情页截图，**尚未在板端验证**：

| 项 | 规格 |
|---|---|
| 型号 | Q8S（商品页标题也写作 QBS-8 million） |
| 传感器 | IMX179，**800 万像素** |
| 接口 | USB 2.0 High Speed，UVC |
| 输出 | MJPG / YUY2 |
| 上限 | 3264×2448 @15fps、2592×1944 @15fps、1920×1080 @60fps（MJPG） |
| YUY2 上限 | 仅 640×480（更高分辨率"无"，因为未压缩带宽不可能） |

**与已测那台的关键差异，会直接影响方案**：

1. 分辨率高 4 倍（800 万 vs 200 万），工件细节更足，但**单帧体积和带宽压力大得多**。
2. **YUYV 不可用**：3264×2448×2 ≈ 16 MB/帧，USB2 等时传输上限约 24 MB/s，物理上带不动；商品页也只给到 640×480。所以这台**只能走 MJPG**，「YUYV 求清晰」的策略对它不成立。
3. 800 万 MJPG 单帧约 0.8~1.5 MB，15fps 需 12~22 MB/s，**贴着 USB2 上限**，实测大概率掉到 8~12 fps。

> **接手前必须先确认用户到底用哪台。** 两台的分辨率、可选格式、最优策略都不同。

---

## 3. 概念澄清（务必先分清，否则后面全错）

| 名词 | 是什么 | 层次 |
|---|---|---|
| **UVC** | USB Video Class，USB-IF 的**设备类协议标准**。相机固件实现它，操作系统因此免驱 | 设备协议 |
| **uvcvideo** | Linux 内核里实现 UVC 的**驱动**，把 UVC 协议翻译成 V4L2 接口 | 内核驱动 |
| **V4L2** | Video for Linux 2，Linux 内核的**视频子系统 + 用户空间 ioctl ABI**。`/dev/videoN` 就是它的门 | 内核接口 |
| **libuvc** | 用户空间**库**，基于 libusb **绕过内核驱动**直连 UVC 设备 | 旁路方案 |
| **ffmpeg** | 通用音视频框架，`libavdevice` 里有 `v4l2` 输入设备，**内部同样调 V4L2 ioctl** | 上层应用 |
| **OpenCV** | 计算机视觉库，`cap_v4l.cpp` 是它的 V4L2 后端 | 上层应用 |
| **v4l-utils / v4l2-ctl** | Linux TV 官方工具集，命令行操作 V4L2 设备 | 官方工具 |

**调用层级**（自上而下）：

```
应用层   v4l2-ctl  ·  ffmpeg  ·  OpenCV  ·  自写程序
              ↓  （都调同一批 ioctl）
接口层   /dev/video0  ←  V4L2 ioctl（QUERYCAP/S_FMT/REQBUFS/mmap/QBUF/STREAMON/DQBUF）
              ↓
内核层   V4L2 核心（videodev） + uvcvideo 驱动
              ↓
设备层   UVC 相机（USB Video Class）

旁路：自写程序 → libusb → libuvc → UVC 相机（不经过内核驱动）
```

**必须纠正的两个常见误解**：

1. **「V4L2 比 ffmpeg 更底层一级」不成立**。两者最终都是 `ioctl()` 进内核，到同一个驱动。差别在于 ffmpeg 每次启动要初始化整个 `libav*`、枚举设备全部能力（格式×分辨率×帧率，每项一次 ioctl）、构建 filter graph，这才产生约 550 ms 的固定开销。
2. **「V4L2 是一个可以下载的库」不成立**。它是内核子系统 + ABI 约定。写程序只需要头文件 `/usr/include/linux/videodev2.h`（板端已随 `linux-libc-dev` 装好）。**没有"V4L2 库"这个东西**。

---

## 4. 为什么插上一个相机会出两个 `/dev/videoN`

**不是两个端口，是同一个 USB 接口导出的两个 V4L2 节点。**

判断依据是 `VIDIOC_QUERYCAP` 返回的 **`device_caps`**（不是 `capabilities`）：

```c
struct v4l2_capability cap;
ioctl(fd, VIDIOC_QUERYCAP, &cap);

/* 若 cap.capabilities 含 V4L2_CAP_DEVICE_CAPS，则 device_caps 才是"本节点"的能力；
   capabilities 是整个物理设备的能力并集，会误导判断。 */
unsigned int eff = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps
                                                             : cap.capabilities;
```

实测值：

| 节点 | `capabilities` | `device_caps` | 位含义 |
|---|---|---|---|
| `/dev/video0` | `0x84a00001` | **`0x04200001`** | `VIDEO_CAPTURE` + `STREAMING` + `EXT_PIX_FORMAT` |
| `/dev/video1` | `0x84a00001` | **`0x04a00000`** | `META_CAPTURE` + `STREAMING` + `EXT_PIX_FORMAT` |

两者差值正是 `0x00800000 = V4L2_CAP_META_CAPTURE`。

**结论**：

- `/dev/video0` = **图像采集节点**，取图就用它。
- `/dev/video1` = **元数据节点（metadata）**，传每帧的配套信息——帧序号、曝光时间、时间戳、场景亮度、PTZ 状态等。它 `ENUM_FMT` 一个格式都枚举不出来，**取不了图**，强行 S_FMT 会失败。
- 为什么设计成这样：UVC 规范允许把元数据与图像分开传输，避免污染图像 buffer；UVC 1.5 起标准化，部分 UVC 1.0 设备也实现了。
- 另外两个接口是麦克风（Audio Control / Audio Streaming），走 ALSA 的 `/dev/snd/*`，不出现在 `/dev/video*`。

**判定命令**（任选）：

```bash
# 用已有工具（推荐，会直接给出结论）
ffmpeg -hide_banner -f v4l2 -list_formats all -i /dev/video1

# 用 sysfs
cat /sys/class/video4linux/video1/name
```

---

## 5. 技术方案对比与选型推理

### 5.1 五个候选

| 方案 | 依赖 | 代码量 | 与底层距离 | 适合场景 | 主要缺点 |
|---|---|---|---|---|---|
| **原生 V4L2 ioctl** | 仅内核头文件（已有） | 200~500 行 | 最近（直接用 ABI） | 产线采集、要求确定性 | 要自己管 buffer/丢帧/JPEG 抠帧 |
| **v4l2-ctl**（v4l-utils） | 需 `apt install v4l-utils` | 0 | 同原生（官方工具） | 现场诊断、应急抓图 | 板端未装；输出 YUYV 时是裸 .yuv，还要转码 |
| **ffmpeg** | 已装（4.2.7） | 0（拼命令行） | 隔一层框架 | 验证、批处理、录视频 | 每次起进程，慢约 550 ms；错误要解析 stderr |
| **OpenCV 4.2.0** | 已装 | 10~50 行 | 隔一层封装 | 需要 `cv::Mat` 直接进算法 | 不显式设 FOURCC 会协商成 YUYV（高分辨率直接失败）；依赖重 |
| **libuvc** | 需编译安装（libusb 依赖） | 20~100 行 | **绕过内核** | 需要访问内核未暴露的厂商扩展单元（XU） | 与内核驱动争抢设备；工业上用得少；破坏"标准路径" |

### 5.2 实测性能（同一台相机，1920×1080，端到端含进程启动）

| 方式 | 耗时 | 输出 | 说明 |
|---|---|---|---|
| **原生 V4L2（本工具）** | **804 ms** | 84.9 KB MJPG | 丢 3 帧后取 1 帧 |
| ffmpeg `-c:v copy` | **1359 ms** | 73.6 KB | 零转码，纯搬运 |
| ffmpeg `-q:v 2` | **1447 ms** | 127.9 KB | 从 MJPG 重编码（细节不会增加） |
| v4l2-ctl | 未实测 | — | 板端未安装；量级应与原生接近 |

其它分辨率（原生 V4L2，MJPG）：

| 请求 | 耗时 | 体积 |
|---|---|---|
| 1920×1080 | 804 ms | 84,913 B |
| 1280×720 | 694 ms | 49,575 B |
| 640×480 | 679 ms | 23,299 B |

**观察**：640×480 也要 679 ms，说明**约 650 ms 是与分辨率无关的固定开销**（打开设备 + 格式协商 + 丢 3 帧 + `STREAMOFF` + 关闭）。想省这 650 ms 只能常开流，但那与"用完释放"矛盾。

### 5.3 选型结论

**推荐「原生 V4L2 单帧 + 用完释放」**，理由按重要性排序：

1. **零依赖**：不需要 ffmpeg/OpenCV/v4l-utils 任何一个，只用一个内核头文件。板子被精简、ffmpeg 被卸载也不会失效。
2. **无版本风险**：V4L2 ABI 由内核保证向后兼容（2.6 → 5.10 代码不变）；ffmpeg 跨大版本会变 ABI，自写 C 代码每跨一版都要重编。
3. **确定性**：耗时稳定在 680~800 ms，无进程调度抖动。
4. **符合用户诉求**：拍完 `STREAMOFF + close`，相机立即释放，不占带宽、不发热。
5. **工业通用**：所有上层方案（ffmpeg/OpenCV/GStreamer）最终都落到这一层，排障时理解它就能解释所有现象。

**ffmpeg 的定位**：只作**诊断工具**和"快速验证设备能不能出图"，不作为正式采集手段。

**libuvc 不采用**：本项目没有访问厂商扩展单元的需求，绕开内核只会带来设备争抢和驱动冲突。

### 5.4 尚未决策的四个选项（等用户拍板）

| 选项 | 内容 | 工作量 | 备注 |
|---|---|---|---|
| **A** | 在自写工具上加「YUYV 取帧 → libjpeg 编码 q=2」 | 小（<80 行） | 零外部依赖，板端 libjpeg-dev 已装 |
| **B** | 以内核官方 `capture.c`（公共领域）为源码基础重做 | 中 | 最"正统"，但仍是自己维护 |
| **C** | 装 `v4l-utils`，用 `v4l2-ctl` 单帧，不写代码 | 极小 | 输出 YUYV 时仍需 ffmpeg 转码 |
| **D** | ffmpeg 外部调用接进 1128 | 小 | 慢 550 ms，出错定位复杂 |

> **建议 A**：满足"清晰 + 零依赖 + 用完释放"三个诉求，且不引入新维护面。

---

## 6. 图像格式与清晰度（已用数据证明）

### 6.1 为什么相机自带的 MJPG 不够清晰

MJPG 是**相机内部**完成的 JPEG 编码：有损、4:2:0 色度采样、块效应。压缩在相机里就发生了，**细节当场丢失，事后怎么重新编码都救不回来**。

### 6.2 同一帧的实测体积（1920×1080）

| 输出形式 | 体积 | 相对 | 细节 |
|---|---|---|---|
| 相机直出 MJPG | **74~85 KB** | 基准 | 已丢失，不可恢复 |
| YUYV → JPEG q=10 | 67,083 B | ≈ 相机 MJPG | 同级 |
| YUYV → JPEG q=5 | 97,406 B | 1.3× | 明显更好 |
| **YUYV → JPEG q=2** | **201,285 B** | **2.4×** | **推荐** |
| YUYV → PNG（无损） | 2,108,956 B | 25× | 极限质量 |
| YUYV 原始帧 | 4,147,200 B | 49× | 下游需支持 YUYV |

推导：相机 MJPG 的质量约等于 libjpeg 的 `q=10`。所以要清晰必须**从 YUYV 取原始帧**再自己编码。

### 6.3 一个必须知道的细节

在 ffmpeg 里 **`-q:v 1` 与 `-q:v 2` 被钳位到同一档**（实测两者都是 201,285 字节）。直接用 `q=2` 即可，不要以为 `q=1` 会更好。

另一点：**从 MJPG 重编码不会增加细节**。实测 `ffmpeg -q:v 2` 从 MJPG 源出发得到 127.9 KB，看着变大，实际只是把压缩伪影放大。

### 6.4 推荐配置

| 场景 | 配置 |
|---|---|
| **检测用清晰单帧（当前这台 1080p）** | YUYV 1920×1080 → libjpeg **q=2** → `.jpg`（约 197 KB） |
| 需要绝对无损 | 同上 → PNG（约 2 MB，多约 100 ms） |
| **800 万 Q8S** | 只能 MJPG 3264×2448（YUYV 带宽不允许），接受其原生压缩质量 |

### 6.5 重要提醒

清晰度的上限是**镜头 + 像素数 + 工件在画面中的占比**，不是编码格式。如果缺陷在画面里只占几十个像素，把 MJPG 换成 YUYV 的收益，远小于把工件放大或换更高分辨率相机。

---

## 7. ffmpeg 版本分析（板端实况）

### 7.1 实际版本

| 项 | 值 |
|---|---|
| 版本 | **4.2.7-0ubuntu0.1**（Ubuntu 官方源最终补丁版，2022 年） |
| libavutil / libavcodec | 56.31.100 / 58.54.100 |
| 编译 | gcc 9（Ubuntu 9.4.0-1ubuntu1~20.04.1），aarch64 |
| v4l2 输入设备 | ✅ 已编入，`-list_formats` / `-input_format` / `-video_size` / `-timestamps` 全部可用 |

结论：**要用的功能这个版本全有，不需要升级。**

### 7.2 版本分界（什么情况下算"大差异"）

**第一层：只用命令行 —— 几乎没有差异。**
`-f v4l2`、`-input_format mjpeg`、`-video_size`、`-frames:v 1`、`-c:v copy -f image2` 这些选项从 2015 年的 2.8 至今未变，4.2 / 4.4 / 5.x / 6.x / 7.x 通用。

**第二层：自己写 C 链接 libav\* —— 每跨一个大版本都要处理。**

| 分界 | 年份 | 影响 |
|---|---|---|
| 2.8 → 3.0 | 2016 | 命令行不变；`av_register_all()` 开始弃用 |
| 3.4 → **4.0** | 2018 | `av_register_all()` **移除**（Ubuntu 18.04 是 3.4，20.04 是 4.2） |
| 4.2 → 4.4 | 2019→2021 | v4l2 无变化（Ubuntu 22.04 是 4.4） |
| 4.4 → **5.0** | 2022 | `avcodec_register_all()` **移除**，一批选项废弃 |
| 5.1 → 6.0 | 2023 | CLI 基本不变（Ubuntu 24.04 是 6.1） |
| 6.1 → **7.0** | 2024 | 移除大量 deprecated API，自写代码改动最大 |

归纳：**差一个大版本（4→5）ABI 必变、需重编；差两个以上（4→6、4→7）API 删除会逼改代码。只调命令行则 4.x~7.x 可原样用。**

### 7.3 风险提醒

Ubuntu 20.04 已过标准支持期，4.2.7 是最终补丁版。**不要用 PPA 升到 6.x/7.x**——会牵动 `libavcodec58` 等系统依赖，可能连带影响机器上其它软件。确需新版应自行编译到 `/opt` 前缀并静态链接。

---

## 8. 已下线（历史记录）：自写工具 `v4l2-tool`

> **本章内容仅作历史留存。该工具已于 2026-12-01 删除，命令与 md5 全部作废。**

### 8.1 定位与边界

- **是什么**：一个独立的最小抓拍工具，运行一次拍一张，拍完退出。给模型训练采数据集用，与 PTC 的 `check_cam_1125` 定位对齐。
- **不是什么**：不是视频录像工具，不做连续流处理，不做推理，不与主工程耦合。
- **依赖**：仅 Linux 内核 UAPI 头 + libstdc++。**不依赖 OpenCV / RGA / RKNN / ffmpeg / v4l-utils**。

### 8.2 文件清单

| 位置 | 路径 | 大小 | md5 |
|---|---|---|---|
| 本机 | `G:\Check\check_cam_uvc/v4l2-tool/src/main.cpp` | 25,557 B（780 行） | `532b383c883853d6c8a2b85686e7af37` |
| 本机 | `G:\Check\check_cam_uvc/v4l2-tool/CMakeLists.txt` | 522 B | `6707d9df486fbdd3e453dd5efedc8bb7` |
| 本机 | `G:\Check\check_cam_uvc/v4l2-tool/build.sh` | 917 B | `b1b7fd801c964f3f05c246bdf7fb911b` |
| 本机 | `G:\Check\check_cam_uvc/v4l2-tool/README.md` | 8,476 B | `83ff9397935a88e6e044f27ee5ff1033` |
| 本机 | `G:\Check\check_cam_uvc/v4l2-tool/build/v4l2-tool` | 34,120 B | `22517c77c5ab97bed2e054e54447c743` |
| 板端 | 曾部署在 `check_cam_uvc/v4l2-tool/` | — | **2026-12-01 已删除**，上表 md5 仅作历史记录 |

> 2026-11-30 变化：`main.cpp` 增加 `--ctrl`（只读控制项枚举）与 check_cam 根目录推导，行数 683 → 780；README 补充诊断工具定位。二进制需在板端（aarch64）重编译后回传本机。

### 8.3 命令行参数

| 参数 | 默认 | 说明 |
|---|---|---|
| `--list` | — | 列出设备支持的格式/分辨率/帧率 + 能力位 + 节点性质判定，然后退出 |
| `--ctrl` | — | **只读**枚举全部 V4L2 控制项（自动对焦/自动曝光/增益/白平衡…）并给出对焦结论，然后退出 |
| `--dev <path>` | `/dev/video0` | 设备节点 |
| `--width` / `--height` | 3264 / 2448 | 请求分辨率；不支持会协商到最近档并打印提示 |
| `--fourcc` | `MJPG` | `MJPG` 或 `YUYV` |
| `--skip` | 3 | 开流后先丢弃的帧数（防拿到旧帧/半帧） |
| `--timeout` | 5000 | 单帧等待超时（ms） |
| `--out` | 自动 | 指定输出文件 |
| `--root` | 自动推导 | check_cam 根目录（取 `build/` 的上上级），决定默认输出位置 |
| `-h`, `--help` | — | 帮助 |

### 8.4 内部流程（对应第 5.3 节的模式）

```
1  open(dev, O_RDWR|O_NONBLOCK)
2  VIDIOC_QUERYCAP      → 用 device_caps 判定是不是采集节点（META_CAPTURE 直接拒绝）
3  VIDIOC_S_FMT         → 设定 fourcc / 宽 / 高；打印"请求值 vs 实际值"
4  VIDIOC_REQBUFS(4) + VIDIOC_QUERYBUF + mmap ×4
5  VIDIOC_QBUF ×4 + VIDIOC_STREAMON
6  select(timeout) → VIDIOC_DQBUF → 丢弃前 skip 帧 → 取 1 帧 → VIDIOC_QBUF 回队
7  VIDIOC_STREAMOFF → munmap ×4 → close      ← 用完释放
```

附加处理：

- **JPEG 抠帧**：MJPG 的 buffer 里可能带脏数据或半帧，所以扫描 `FF D8` 起点与 `FF D9` 终点，只写完整的那段；不完整则继续取，最多重试 `retry`（默认 10）帧。
- **`xioctl()` 封装**：对 `EINTR` 重试，避免信号打断导致误判失败。
- **格式协商提示**：若设备把 3264×2448 改成 1920×1080，会打印"设备把格式改成了最接近的可用档位"，不静默。
- **输出命名**：`<root>/photo/uvc/<方法>/<YYYYMMDD_HH>/<YYYYMMDD_HHMMSS>_<方法>.jpg`（`<方法>` = `mjpg` / `yuyv` / `ffmpeg`，2026-12-01 起按方法分目录）；时间戳只取一次（避免跨秒导致目录与文件名不一致）。
- **最后一行单独打印路径**，方便脚本 `| tail -1` 取。

### 8.5 代码来源声明（接手者必须知道）

| 部分 | 来源 |
|---|---|
| 整体流程结构（QUERYCAP → S_FMT → REQBUFS → mmap → QBUF → STREAMON → 循环 → STREAMOFF → munmap） | 参照 **Linux 内核官方示例 `capture.c`**（公共领域，可无限制使用），但**不是逐行复制**，是重写实现 |
| `xioctl()` EINTR 重试 | 同内核示例 |
| **丢前 N 帧策略** | 本项目补充（UVC 流式特性，官方示例没有） |
| **JPEG SOI/EOI 抠帧** | 本项目补充（应对半帧/脏数据） |
| **`device_caps` 判定节点性质** | 本项目补充（见 8.6 缺陷记录） |
| **自动命名与目录约定** | 本项目补充（对齐 `check_cam_1125`） |

> **诚实结论：这份代码是 AI 生成的，不是社区长期维护的成熟项目。** 若用户要求"必须用成熟代码"，应改用内核 `capture.c` 原版裁剪，或 `v4l2-ctl`。见 5.4 的 B/C 选项。

### 8.6 已知缺陷与修复记录（重要，勿回退）

**缺陷**：初版用 `cap.capabilities` 判断"是否采集设备"。但 `capabilities` 是整个物理设备的能力**并集**，`/dev/video1`（元数据节点）也会被误判为可采集，导致后面 `ENUM_FMT` 返回空、`S_FMT` 失败，报错信息误导。

**修复**：改为在 `V4L2_CAP_DEVICE_CAPS` 存在时优先用 `cap.device_caps`；并显式识别 `V4L2_CAP_META_CAPTURE`，直接给出"这是元数据节点，不能取图"的中文提示，返回码 `3`。

**验证**：`--dev /dev/video1` 现在输出

```
能力      : META_CAPTURE STREAMING EXT_PIX_FORMAT
原始值    : capabilities=0x84a00001 device_caps=0x04a00000
结论      : 这是**元数据节点**，只传每帧的元数据，不能取图
```

### 8.7 编译与部署

```bash
# 板端（本地编译，原生 aarch64，无需交叉编译）
cd <v4l2-tool 目录 —— 已删除>
./build.sh                # 增量
./build.sh clean          # 彻底重编

# 本机验证（WSL，只验编译不验设备）
# 该工具已删除，不再有编译步骤
```

`build.sh` 含**缓存自愈**：若 `build/CMakeCache.txt` 里的 `CMAKE_HOME_DIRECTORY` 与当前目录不一致（项目搬家/改名），自动清缓存重建。

编译验证结果：WSL **0 warning**，板端 aarch64 **0 warning**。

### 8.8 返回值约定

| 返回码 | 含义 |
|---|---|
| 0 | 成功，已落盘 |
| 1 | 参数错误 / 打印帮助 |
| 2 | 打不开设备（未插、权限、节点不存在） |
| 3 | 不是采集节点（元数据节点）/ 不支持 STREAMING |
| 4 | 设定格式失败 / `--fourcc` 非法 |
| 5 | 申请 buffer / mmap 失败 |
| 6 | 入队 / 开流失败 |
| 7 | 超时或无完整帧 |

---

## 9. 板端已部署内容清单

### 9.1 新增（本次工作唯一新增的目录）

```
/home/ztl/program/Check/check_cam_uvc/v4l2-tool/
├── CMakeLists.txt      522 B   与本地一致
├── README.md         6,168 B   与本地一致
├── build.sh            917 B   与本地一致
├── src/main.cpp     22,239 B   与本地一致
└── build/
    ├── check_cam_uvc  34,120 B  md5 bc7bfafc4fa74a87c41e64f365ea5d9b
    └── （CMake 缓存与中间文件，可删，./build.sh 会重建）
```

### 9.2 板端 `/tmp` 下的测试产物（**可随时删除，不属于交付物**）

| 文件 | 大小 | 用途 |
|---|---|---|
| `/tmp/t_1920.jpg` | 84,913 | 原生 V4L2，MJPG 1080p |
| `/tmp/t_1280.jpg` | 49,575 | 原生 V4L2，MJPG 720p |
| `/tmp/t_640.jpg` | 23,299 | 原生 V4L2，MJPG VGA |
| `/tmp/t_yuyv.yuv` | 4,147,200 | 原生 V4L2，YUYV 1080p 原始帧 |
| `/tmp/y_q1.jpg` `y_q2.jpg` | 201,285 ×2 | YUYV→JPEG q=1/q=2（钳位后同值） |
| `/tmp/y_q5.jpg` | 97,406 | YUYV→JPEG q=5 |
| `/tmp/y_q10.jpg` | 67,083 | YUYV→JPEG q=10 |
| `/tmp/y.png` | 2,108,956 | YUYV→PNG 无损 |
| `/tmp/ff_copy.jpg` | 73,576 | ffmpeg `-c:v copy` |
| `/tmp/ff_reenc.jpg` | 127,882 | ffmpeg `-q:v 2`（从 MJPG 重编码） |
| `/tmp/log_*.txt` | 200 左右 | 三次抓拍的 stdout |

### 9.3 明确**没有**改动的地方（接手者请勿误以为已改）

| 路径 | 状态 |
|---|---|
| `check_test.old.1125` / `check_test.old.1128` | **未动**。仍为 PTC 串口相机 + yolov8 推理 |
| `check_cam_1125` | **未动**。仍为 PTC 串口相机抓拍工具 |
| `check_test`（主版本） | **未动** |
| `pctest`（厂商 PTC 示例） | **未动**，仅阅读分析 |
| `config/devices.json`（各工程） | **未动**。没有新增 `UVC_CAMERA` 设备项 |
| 内核、驱动、系统包 | **未动**。没有 `apt install`，没有 `modprobe`，没有编内核 |

### 9.4 本机对应位置

```
G:\Check\check_cam_uvc/v4l2-tool/             代码（与本机 build/ 内含 aarch64 二进制）
G:\Check\_work\uvc_detect\         两张对比图（mjpg_1080.jpg / yuyv_q2_1080.jpg）
G:\Check\check_cam\                本文档所在目录
```

---

## 10. 测试记录（可复现）

### 10.1 设备识别

```bash
lsusb
ls -l /dev/video*
dmesg | grep -aiE 'uvcvideo|Found UVC'
for v in /dev/video0 /dev/video1; do cat /sys/class/video4linux/$(basename $v)/name; done
```

结果：`0c45:636b`，`uvcvideo: Found UVC 1.00`，`video0`/`video1` 均存在。

### 10.2 能力与格式枚举

```bash
ffmpeg -hide_banner -f v4l2 -list_formats all -i /dev/video0
ffmpeg -hide_banner -f v4l2 -list_formats all -i /dev/video1
```

结果：video0 = `VIDEO_CAPTURE`，13 档 MJPG（≤30fps）+ 13 档 YUYV（≤25fps，1080p 仅 5fps）；video1 = `META_CAPTURE`，无格式可枚举。

### 10.3 单帧抓拍（原生 V4L2 / MJPG）

```bash
cd <v4l2-tool 目录 —— 已删除>
for spec in "1920 1080" "1280 720" "640 480"; do
  set -- $spec
  t0=$(date +%s%N)
  ./build/check_cam_uvc --width $1 --height $2 --skip 3 --out /tmp/t_$1.jpg
  t1=$(date +%s%N); echo "$1x$2 $(( (t1-t0)/1000000 )) ms"
done
```

结果：804 / 694 / 679 ms，84,913 / 49,575 / 23,299 B，三张 JPEG 的 SOI/EOI 均正确。

### 10.4 YUYV 取帧并转码

```bash
./build/check_cam_uvc --fourcc YUYV --width 1920 --height 1080 --out /tmp/t_yuyv.yuv
ffmpeg -f rawvideo -pix_fmt yuyv422 -s 1920x1080 -i /tmp/t_yuyv.yuv -q:v 2 /tmp/y_q2.jpg
ffmpeg -f rawvideo -pix_fmt yuyv422 -s 1920x1080 -i /tmp/t_yuyv.yuv /tmp/y.png
```

结果：YUYV 4,147,200 B；q=2 → 201,285 B；PNG → 2,108,956 B。

### 10.5 ffmpeg 对比

```bash
ffmpeg -f v4l2 -input_format mjpeg -video_size 1920x1080 -i /dev/video0 \
       -frames:v 1 -c:v copy -f image2 /tmp/ff_copy.jpg     # 1359 ms, 73,576 B
ffmpeg -f v4l2 -input_format mjpeg -video_size 1920x1080 -i /dev/video0 \
       -frames:v 1 -q:v 2 /tmp/ff_reenc.jpg                 # 1447 ms, 127,882 B
```

### 10.6 设备释放验证

抓拍结束后 `dmesg` 无新增错误，进程退出后无任何进程持有 `/dev/video0`（`fuser` 未安装，可用 `lsof` 或再次立即抓拍验证）。

### 10.7 编译验证

| 环境 | 命令 | 结果 |
|---|---|---|
| WSL (x86_64) | `cmake + make -j8` | rc=0，**0 warning** |
| 板端 (aarch64) | `./build.sh` | rc=0，**0 warning** |

---

## 11. 与主工程的集成设计（**未实施**，等决策）

### 11.1 为什么不能复用现有相机代码

`serial_camera_device.cpp` 是 PTC 私有 CDC 协议栈（`/dev/ttyACM0` + `0x56/0x76` 帧 + `0x36` 触发 + `0x32` 分块读）。UVC 是 V4L2（`/dev/video0` + ioctl + 流式被动收帧）。**设备节点、取图模型、参数控制三处全不同**，无法复用，只能新增设备类。

### 11.2 需要改动的 6 处

| # | 位置 | 改动 |
|---|---|---|
| 1 | 新增 `include/data_layer/device/uvc_camera_device.h` + `src/.../uvc_camera_device.cpp` | 实现 `UvcCameraDevice : DeviceBase`；`start()` 打开设备并**常开流**；`writeCommand("CAPTURE")` 丢 2~3 帧取 1 帧并发布到 `frameBuffer`；`stop()` 关流释放 |
| 2 | `include/common/config/device_spec.h` | `DeviceType` 枚举加 `UVC_CAMERA`；`DeviceSpec` 加 `video.device`、`video.fourcc`、`video.quality` 字段 |
| 3 | `src/data_layer/device/device_factory.cpp` | 注册 `UVC_CAMERA` 的建造者与工厂（与现有 7 类并列） |
| 4 | `config/devices.json` | 新增一台相机，`type: "UVC_CAMERA"`，`video.device: "/dev/video0"`，`fourcc: "YUYV"`，分辨率沿用 `camera.resolution` |
| 5 | `src/common/app/app.cpp` 的 `preflight` | 增加检查项：`/dev/video*` 是否存在、`device_caps` 是否含 `VIDEO_CAPTURE` |
| 6 | `src/business_layer/ai_service.cpp` | **零改动**，输入仍是 JPEG 文件路径（若走 YUYV 需在设备层内编码成 JPEG 再落盘） |

`CaptureService`、`InspectionFlow`、业务层判定、归档目录结构**均不改**。

### 11.3 关键取舍：常开流 vs 每次开关

| | 每次开关（当前工具做法） | 常开流（建议用于产线） |
|---|---|---|
| 单次成本 | 约 650 ms 固定开销 | 丢 2~3 帧 ≈ 100~150 ms |
| 资源占用 | 拍完立即释放，不发热 | 一直占 USB 带宽、持续发热 |
| 适用 | 偶发抓图、采数据集 | 产线节拍 < 1 s / 件 |
| 风险 | 无 | 设备被长期占用，异常时需 watchdog 复位 |

**建议**：采数据集用"每次开关"（即现有工具）；接产线用"常开流"。两者不要混用同一份配置。

---

## 12. 坑与注意事项（踩过的，别再踩）

| # | 坑 | 现象 | 处理 |
|---|---|---|---|
| 1 | 用 `capabilities` 判断节点 | `/dev/video1` 被误判为采集节点，后续 `S_FMT` 失败 | 用 `device_caps`（见 8.6） |
| 2 | UVC 是流式，打开立刻取帧 | 拿到的是上一帧／陈旧画面 | 先丢 2~3 帧（`--skip`） |
| 3 | 高分辨率前几帧不完整 | 半帧、花屏、`bytesused` 偏小 | 校验 `FFD8…FFD9`，不完整就继续取 |
| 4 | 忘记 `STREAMOFF` | 设备一直"忙"，下次 open 失败或带宽被占 | 必须 `STREAMOFF` + `munmap` + `close` |
| 5 | YUYV 高分辨率 | 以为能出 1080p@30，实际只有 5fps | 见 2.2 帧率表；未压缩带宽限制 |
| 6 | 以为 `-q:v 1` 比 `q=2` 好 | 实测输出字节数完全相同 | ffmpeg 钳位，用 `q=2` |
| 7 | 从 MJPG 重编码求清晰 | 体积变大但细节没增加 | 必须从 YUYV 起 |
| 8 | `apt upgrade` 升 ffmpeg 到 6.x/7.x | 牵动 `libavcodec58` 等依赖，可能崩系统 | 不要升；需要新版就自编到 `/opt` |
| 9 | 用 `lsusb` 的名字认设备 | 显示 `Microdia USB 2.0 Hub`，与真实产品名不符 | 以 sysfs `manufacturer`/`product` 为准 |
| 10 | 把 `dmesg` 的 `cannot get freq at ep 0x84` 当故障 | 误以为取图有问题 | 那是音频端点提示，与视频无关 |
| 11 | Windows 上用 `pscp` 传中文文件名 | 板端出现 GBK 乱码文件 | 传英文名到 `/tmp`，再用板端 `python3` 按 UTF-8 写回（本项目历史做法） |
| 12 | 板端 `/usr/bin/time` 不存在 | 计时脚本报错 | 用 `date +%s%N` 差值计时 |

---

## 13. 命令速查

```bash
# ── 设备识别 ─────────────────────────────
lsusb
ls -l /dev/video*
dmesg | grep -aiE 'uvcvideo|Found UVC'
cat /sys/class/video4linux/video0/name

# ── 能力与格式 ───────────────────────────
ffmpeg -hide_banner -f v4l2 -list_formats all -i /dev/video0
ffmpeg -f v4l2 -list_formats all -i /dev/video0

# ── 抓图（原生 V4L2，MJPG）───────────────
cd <v4l2-tool 目录 —— 已删除>
./build/check_cam_uvc                                  # 1080p MJPG
./build/check_cam_uvc --width 1920 --height 1080 --skip 3 --out /tmp/a.jpg

# ── 抓图（YUYV 求清晰）────────────────────
./build/check_cam_uvc --fourcc YUYV --width 1920 --height 1080 --out /tmp/a.yuv
ffmpeg -f rawvideo -pix_fmt yuyv422 -s 1920x1080 -i /tmp/a.yuv -q:v 2 /tmp/a.jpg

# ── ffmpeg 应急抓图 ───────────────────────
ffmpeg -f v4l2 -input_format mjpeg -video_size 1920x1080 -i /dev/video0 \
       -frames:v 1 -c:v copy -f image2 /tmp/a.jpg

# ── 编译 ─────────────────────────────────
./build.sh            # 增量
./build.sh clean      # 彻底重编
```

---

## 14. 变更记录

| 日期 | 变更 |
|---|---|
| 2026-11-29 | 新建 `v4l2-tool`（原生 V4L2 单帧抓拍，零依赖），WSL 与板端双端 0 warning |
| 2026-11-29 | 修复 `device_caps` 判定缺陷：元数据节点不再被误判为采集节点 |
| 2026-11-29 | 完成设备实测（Sonix 0c45:636b）、五方案对比、格式清晰度对比、ffmpeg 版本分析 |
| 2026-11-29 | 补传板端 `README.md`，回传最新二进制；两端 md5 一致（`bc7bfafc`） |
| 2026-11-29 | 建立 `G:\Check\check_cam` 并输出本文档，供交接使用 |
| 2026-11-29 | 用户决策：单帧清晰优先 + 代码必须有官方来源。确立路线 X（官方 capture.c + tail + ffmpeg，零自写），WSL 双版本编译 0 warning，交付至 `G:\Check\check_cam\kernel-capture-yuyv`；`v4l2-tool`降级为诊断工具（见第 16 节） |
| 2026-11-29 | 板端部署实测：发现官方 2s select 超时不足（相机 YUYV 1080p 首帧 ≈2.4s），补丁增至 4 行；端到端稳定 ≈3.9s/张（c=2）；优化定档 count=2、中间文件走 tmpfs、`-threads` 无收益不采用（第 16 节） |
| 2026-11-30 | 存档 `_history/`；优化实验四组（色度 4:2:2 已最优、首帧欠曝证据否决 count=1、PNG 收益可忽略、计时无退化），确认双指标已达上限，默认参数不变；样张入 `samples/`（第 16.5 节） |
| 2026-11-30 | 用户提出 16MP 相机；核实板上仍为 2MP Sonix（16MP 未上板）；预建 MJPG 直出管道（补丁 0002 + grab.sh，零自写取帧，不重编码），2MP 相机验证 c=1 925ms / c=2 ≈1.0s（对比 YUYV 3.9s）；当晚样张过曝**原以为是环境光变化，11-30 已更正为 AE 未收敛**（第 16.6 节） |

---

## 15. 交接注意事项（给下一位 AI）

1. **先确认用户用哪台相机**（Sonix 1080p 已实测 / Q8S 800 万未验证），两者策略不同。
2. **不要动 `check_test.old.1125` / `1128` 的相机代码**——那是 PTC 串口相机，与 UVC 无关。集成 UVC 需按第 11 节新增设备类，不是改 `serial_camera_device.cpp`。
3. **不要擅自 `apt install` 或升级 ffmpeg**，板端空间只剩 9.5G，且升级会牵动系统依赖。
4. **板端操作纪律**：改前备份；先 WSL 验证再上板；不删除未确认的目录。
5. **本工具是 AI 生成的**，不是社区成熟项目。若用户明确要求"必须用成熟代码"，改走内核 `capture.c`（公共领域）或 `v4l2-ctl`，见 5.4 的 B/C。
6. **测试产物在 `/tmp`**，可安全删除；`v4l2-tool/build/`、`kernel-capture-*/build/` 都可 `./build.sh clean` 重建。

---

## 16. 路线 X：纯官方工具单帧抓拍（2026-11-29 已定案并交付）

> 决策背景：用户要求「单张图尽可能清晰、不要视频流、单帧耗时不能太久」，并且**实现必须使用官方源码，不允许自写代码，所用代码要有来源依据**。现有 自写工具是 AI 生成实现，不满足该要求，自此降级为诊断工具。

### 16.1 决策结论

| 项 | 结论 |
|---|---|
| 采集实现 | **路线 X：纯官方工具，零行自写**（用户 2026-11-29 拍板） |
| 清晰度策略 | 维持第 6 节结论：YUYV 原始帧 → JPEG q=2（≈200 KB） |
| 单帧耗时 | **板端实测 ≈3.9~4.1 s（c=2）**：固定开销 ≈0.5 s + **相机固件 YUYV 1080p 首帧初始化 ≈2.4 s**（用户态无法消除）+ 第 2 帧等待 0.2 s + ffmpeg 编码 ≈0.6 s；明细见 `kernel-capture-mjpg/docs/user-guide.md` 板端实测节 |
| 定位 | 数据集采集 / 检测抓拍；第 11 节主工程集成设计不变，产线节拍紧时再评估常开流 |

### 16.2 实现构成（每个部件都有出处）

| 部件 | 来源 | 说明 |
|---|---|---|
| `capture` | 内核官方示例 `capture.c`，**v5.10**（与板端内核 5.10.226 同版本系列），许可声明 "This program can be used and distributed without restrictions." | 采集骨架官方原样；**补丁 = 4 行常量**（`-f` 示例值 640×480 → 1920×1080 + 帮助文本同步 + select 超时 2s→8s，最后一项为板端实测所迫，见下） |
| `tail` / `wc` / `date` | GNU coreutils（系统自带） | 取最后一帧（等价丢前 N−1 帧，防陈旧画面，即第 12 节坑 #2 的官方实现方式）、帧字节数完整性校验 |
| `ffmpeg` | Ubuntu 官方源 4.2.7（板端已装） | YUYV→JPEG q=2，命令与第 10.4 节实测一致 |
| `grab.sh` | 编排脚本 | 只做参数解析与按序调用，**不含任何图像处理逻辑**；若连编排脚本都不要，可按 README 手敲三条命令 |

> 用词更正：本文档 5.4/15 节把 capture.c 许可写作「公共领域」不准确，官方原文是 "can be used and distributed without restrictions"（可无限制使用与分发），含义等效。

### 16.3 文件位置

| 位置 | 内容 |
|---|---|
| `G:\Check\check_cam_uvc/` | 交付包：`src_orig/capture.c`（官方原文逐行转录，SHA-256 基准见其 PROVENANCE.md）、`src/capture.c`（常量补丁 + `-s` 补丁）、`src_mjpg/capture.c`、`patches/0001~0004`、两个 `grab.sh`、`README.md`、`PROVENANCE.md` |
| 板端（**已部署**） | `/home/ztl/program/Check/check_cam_uvc/`；部署与使用步骤见 `kernel-capture-mjpg/docs/user-guide.md` 第 0~3 步 |
| `G:\Check\check_cam_uvc/v4l2-tool/` | 诊断工具：`--list`（格式枚举 / 节点性质判定）与 `--ctrl`（只读控制项，含自动对焦状态）；同时为 `grab.sh --width auto` 提供最大 MJPG 档 |

### 16.4 已完成 / 未完成

- ✅ 官方源获取与转录核对（kernel.org v5.10 文档源）、4 行补丁、编排脚本、PROVENANCE（逐部件出处 + SHA-256 基准）
- ✅ WSL 编译验证：补丁版与官方原文版均 `gcc -O2 -Wall` **rc=0、0 warning**；补丁版 `--help` 已确认显示 1920×1080
- ✅ 本机交付：`G:\Check\check_cam_uvc/`，与构建工作区 `diff -r` 逐字节一致
- ✅ 板端部署与实测（2026-11-29）：`/home/ztl/program/Check/check_cam_uvc/` 编译运行成功，端到端 ×3 稳定 ≈3.87~3.92 s（c=2），JPEG SOI/EOI 正确。**实测发现并修复**：官方示例固定 2 s select 超时，而该相机 YUYV 1080p 开流后首帧需 ≈2.4 s（固件行为；官方原版 640×480 时 645 ms 跑通，证明代码路径正常），补丁追加第 4 行常量（超时 2s→8s）。已落地优化：默认 `--count=2`（实测扫描定档）、中间文件走 tmpfs；`ffmpeg -threads 4` 实测无收益不采用
- ✅ 样张可供目检：板端 `/tmp/final_c1.jpg`（count=1）与 `/tmp/final_c2.jpg`（count=2，默认），对比首帧曝光是否收敛
- ✅ Q8S / 16MP 方案：高分辨率仅 MJPG（第 2.3 节），取末帧已用 coreutils 的 SOI/EOI 定位实现（`grab.sh`，零自写），不再需要"最小自写工具"；分辨率改为执行期 `-s WxH` 传入（补丁 0003/0004），**换相机无需改源码重编译**（详见第 17 节）

### 16.5 优化实验与上限确认（2026-11-30）

> 背景：用户要求在 11-29 版基础上「提高清晰度 + 提速」。先存档 `_history/`（沿用 `old.MMDD` 命名惯例），再以官方工具做四组实验。**结论：当前配置已在该相机 + 官方工具口径下的双指标上限，默认参数未改。**

| 实验 | 结果 | 结论 |
|---|---|---|
| 色度采样检查（ffprobe） | JPEG 为 `yuvj422p`（4:2:2），与 YUYV 源一致 | 编码环节无隐藏色度损失，此项无提升空间 |
| 逐帧质量对比（一次 c=3 采集，分帧各自编码） | frame1=168 KB，frame2=264 KB，frame3=255 KB；**目检 frame1 明显欠曝**（AE 爬升中） | **首帧 AEC 未收敛，count≥2 是清晰度硬要求**；`--count 1` 提速 0.2 s 被证据否决 |
| PNG 无损对比（同帧） | 2,241,419 B，编码 1100 ms（+≈0.5 s） | q=2 已接近视觉透明，PNG 收益可忽略，不采用 |
| 端到端计时复验 ×2 | 3.94 / 4.05 s | 与 11-29 实测一致，无退化 |

样张（板端实拍拉回，可目检）：`G:\Check\check_cam_uvc/samples/frame1.jpg`（欠曝首帧）/ `frame2.jpg` / `frame3.jpg`（收敛帧）。

**耗时上限分解**（c=2 ≈3.9 s）：固定 0.5 s + **相机固件首帧初始化 2.4 s（用户态无旋钮）** + 帧等待 0.2 s + ffmpeg 0.6 s。
**清晰度上限**：镜头 + 像素数（2MP）+ 工件占比（第 6.5 节）。软件侧 YUYV 4:2:2 + q=2 + 弃首帧已全部到位。
**后续可选项**（均需用户决策）：固定曝光（场景/光源固定后锁 UVC 曝光，避免 AE 波动）、PNG 无损档、Q8S 接入；提速的两条老路（MJPG 直出 ≈0.8 s 但清晰度 q≈10、常开流但需自写守护代码）维持不做。

### 16.6 16MP 相机与 MJPG 直出管道（2026-11-30）

> 背景：用户提出「我的摄像头是 1600 万的，要保证图片能接收 1600 万，同时运行流畅、减少开销」。

**板上事实**：`lsusb`/dmesg/枚举显示板上仍只有 2MP Sonix `0c45:636b`（最高 1920×1080，2026-11-29 23:39 枚举，当日无新 USB 插入事件）。**16MP 相机未上板**；2MP 传感器不可能由软件变出 16MP，需用户上实体相机后重新枚举。

**物理依据**：USB2 等时带宽 ≈24 MB/s ⇒ 16MP 的 YUYV（32 MB/帧）不可行，>2MP 相机的高分辨率**只有 MJPG**；MJPG 在相机端已编码为 JPEG，板上零转码——与「流畅、少开销」诉求天然一致。

**已建管道（零行自写代码）**：
- `src_mjpg/capture.c` = 官方 capture.c + 补丁 0002（5 行常量：MJPG 1920×1080 + 超时 8s），出处与许可同 16.2；
- `grab.sh` = 纯编排：抓帧后用 coreutils（`grep -abo` 找最后一处 SOI → `tail` → 第一处 EOI → `head` 截齐）取最后一帧，**不重编码**；原理与边界见 `kernel-capture-mjpg/docs/sources-and-patches.md` 3.5 节。此前"需自写取帧小工具"的顾虑已消除；
- 在 2MP 相机上验证通过：**c=1 925ms / c=2 ≈1.0s / c=3 1.16s**（对比 YUYV 管道 3.9s，快约 4 倍），ffprobe 确认输出为合法 1920×1080 MJPEG；已知的 MJPG 帧头脏数据坑（交接文档 8.4）由 SOI 定位天然规避。

**16MP 上板待办（2026-11-30 修订:代码已就绪,无需改源码）**：① `ffmpeg -f v4l2 -list_formats all -i /dev/video0` 确认真实最大档（marketing 像素常有水分）；② 直接 `./grab.sh`（自动取该档）；③ 按实测单帧体积调 `--min-size`；④ 实测端到端与画质。详见第 17.3 节。

**当晚样张过曝说明**：`samples/mj_1080p.jpg`、`yy2_dark.jpg` 拍摄时**被误判为环境光变化**；11-30 逐帧测亮度后确认真因是 **AE 需 20+ 帧才收敛**，当时脚本只抓 2 帧取末帧，必然拿到未收敛的全白帧。现已由"抓 N 帧 + signalstats 选帧"修复；正式质检需控制光源，"固定曝光"选项价值因此上升。

**板端状态与剩余优化（2026-11-30 深夜收尾）**：当晚板端网络中断（ping 100% 丢包），16MP 枚举暂未执行。此后网络恢复并完成复测（第 17.4 节）。剩余优化项：已落地 6 项（MJPG 直出 / tmpfs / SOI-EOI 取帧 / select 超时 / `-s` 传参 + 自动选档 / 对焦只读诊断）；待硬件 1 项（16MP 实测）；待决策 2 项（固定曝光锁、best-of-N 选帧，均需装 `v4l-utils`）。全景表见 `kernel-capture-mjpg/docs/user-guide.md`。

---

## 17. 目录重构与 16MP 预备（2026-11-30）

### 17.1 目录合并：check_cam 成为 UVC 方法根目录

**动机**：UVC 相关实现原先散在三个并列目录（`kernel-capture-yuyv`、`_history/`、`v4l2-tool`），文档目录 `check_cam` 只是摆放说明文件。改为以 `check_cam` 为唯一根目录，代码、文档、样张同属一处，便于交接与后续接进 1128。

**两端结构（本机 `G:\Check\check_cam\` 与板端 `/home/ztl/program/Check/check_cam_uvc/` 完全一致）**：

```
check_cam/
├── README.md                       总索引
├── uvc-technical-design-and-handover.md    本文
├── kernel-capture-yuyv/                    正式采集(路线 X)
├── _history//           2026-11-29 历史快照(只读)
├── check_cam_uvc/                  诊断工具(--list / --ctrl)
└── photo/uvc/<方法>/<YYYYMMDD_HH>/  三条管道同一根，按方法再分一层（mjpg/yuyv/ffmpeg）
```

**路径依赖检查结论**（搬家前后逐项核对）：

| 依赖 | 是否受影响 | 依据 |
|---|---|---|
| `grab.sh` / `grab.sh` 定位 `capture` 二进制 | 否 | 用 `$(dirname "$0")` 推导，随目录整体移动 |
| 脚本输出目录 | **是,已改** | 原为脚本同级 `photo/`，现统一为上一级 `check_cam_uvc/photo/uvc/<方法>/` |
| `v4l2-tool`推导根目录 | **是,已改** | 原 `deduceRoot()` 返回工具目录；现取其上层的 `check_cam` 作为 `--root`，输出对齐 |
| `grab.sh` 自动选档依赖诊断工具 | 新增依赖 | 路径 `../check_cam_uvc/build/check_cam_uvc`，可用 `UVC_LIST_BIN` 覆盖 |
| `CMakeLists.txt` / `build.sh` | 否 | 均为相对路径 + `build.sh` 内建旧缓存检测（`CMAKE_HOME_DIRECTORY` 不一致自动清缓存） |
| 1128 主工程 | 否 | 未引用本目录任何路径（集成尚未实施） |

### 17.2 补丁 0003/0004：分辨率改为执行期传参

原补丁把分辨率编译期写死为 1920×1080，换 16MP 相机必须改源码重编译。本次新增 `-s WxH`：

```bash
capture      -d /dev/video0 -f -s 4608x3456 -c 2 -o > raw.yuyv
capture_mjpg -d /dev/video0 -f -s 4608x3456 -c 2 -o > raw.mjpg
```

改动 18 行：2 个全局变量 + `-s` 选项解析（`sscanf("%dx%d")`，非法值报错退出）+ `S_FMT` 改用变量 + 帮助文本。**不带 `-s` 时行为与旧版完全一致**，历史实测数据仍有效。逐条改动与边界声明见 `kernel-capture-mjpg/docs/sources-and-patches.md` 3.1 节——这是本项目唯一一处"逻辑"改动（此前仅有常量补丁），已如实标注。

### 17.3 MJPG 档位自动探测

`grab.sh --width auto`（默认）调用诊断工具 `--list`，在其 `(MJPG)` 段中取面积最大的 `WxH`，再经 `-s` 传给 `capture_mjpg`：

```
ffmpeg -list_formats  →  awk 取 (MJPG) 段最大 WxH  →  capture_mjpg -s WxH
```

解析实现在脚本内为纯 awk 文本处理，不含图像逻辑。找不到诊断工具时报错退出（rc=4）并提示改用显式 `--width/--height`，不会静默猜一个错误分辨率。

**结果：16MP 相机上板后不需要改源码、不需要重编译，`./grab.sh` 直接可用。**

### 17.4 自动对焦：程序不控制

用户明确要求：相机有自动调焦功能，程序**不要**去控制它。据此确定策略：

1. 抓拍流程（`capture.c`、两个脚本）**不发送任何对焦相关 ioctl**，不写 `focus_auto` / `focus_absolute`。官方 `capture.c` 本身不含控制项代码，此策略与"零自写"口径一致。
2. 诊断工具新增 `--ctrl`：只读枚举 `VIDIOC_QUERYCTRL` 全部控制项，打印名称/当前值/范围，并在末尾给出一行结论——有且开启 / 有但关闭 / 无此控制项。
3. 若结论为"有但关闭"，文档给出**手动执行一次**的 `v4l2-ctl` 命令（需 `v4l-utils`），工具本身不代劳，避免与固件 AF 循环竞争。
4. 已知代价：开流首帧可能处于寻焦过程，用 `--count 3` 多抓一帧规避；不引入软件对焦。

### 17.5 板端复测记录（2026-11-30 11:43~11:47，目录迁移后）

| 项目 | 结果 |
|---|---|
| 板端目录迁移 | `kernel-capture-yuyv`、`v4l2-tool`移入 `check_cam/`；迁移前已打包备份 `/home/ztl/_bak_1130/uvc_dirs_before_move.tgz`（93 KB） |
| `build.sh` 自愈 | 检测到 `CMakeCache` 指向旧路径 `/home/ztl/program/Check/check_cam_uvc`，自动清缓存重建 —— 搬家逻辑在真实环境验证通过 |
| 板端重编译 | `capture` / `capture_mjpg` / `v4l2-tool`全部 `gcc/g++ -O2` 通过，0 warning |
| `--list` | `/dev/video0` 采集节点 + `/dev/video1` 元数据；MJPG 与 YUYV 最大档均 1920×1080（YUYV 限 5 fps） |
| `--ctrl` | 列出 14 项控制项；`Exposure, Auto = 3`（自动）、`Exposure (Absolute) = 157`、`White Balance, Auto = 1`；**[对焦] 未上报自动对焦控制项**（该 2MP 模组为定焦） |
| `grab.sh` ×2 | 4297 ms / 3916 ms，输出落 `check_cam_uvc/photo/uvc/mjpg/20261130_11/`（当时未分方法，仅作历史） |
| `grab.sh` ×2（auto） | 983 ms / 851 ms；自动探测输出「MJPG 最大档: 1920x1080」；ffprobe 确认 1920×1080 MJPEG |
| `-s` 传参验证 | `--width 1280 --height 720` → 输出确为 1280×720（36 KB），证明执行期分辨率生效 |
| 两端一致性 | 11 个关键文件 md5 逐一致（源码、脚本、补丁、README、PROVENANCE、main.cpp、根 README） |
| 成像 | **严重过曝**（样张白场，工件可见但细节过曝）——AE 在背光白台上把曝光推到上限，非管道问题；解决需锁曝光或控光（待决策） |

### 17.6 待办

1. **16MP 相机上板实测**（唯一阻塞：硬件）。
2. **过曝治理**：装 `v4l-utils` 锁曝光/白平衡，或现场控光（需用户批准 apt）。
3. **接进 1128**：新增 `UvcCameraDevice`，内部可 `fork/exec` `grab.sh`；需先定用哪台相机。
