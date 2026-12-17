# check_cam_uvc — UVC 摄像头取图方法根目录

板端位置：`/home/ztl/program/Check/check_cam_uvc/`（本机镜像 `G:\Check\check_cam_uvc\`）

> 本目录只放 **UVC 视频类相机**（`/dev/videoN`，内核 `uvcvideo` 驱动，免驱）。
> 串口指令相机（PTC 私有 CDC 协议，`/dev/ttyACMN`）在 `check_cam_1125/`、`pctest/`、
> `check_test.old.1125/1128`，**两条路线没有一行代码可复用**，不要混。
>
> **本文件只是索引。** 每个方法的启动、参数、画质、排障都写在它自己的 `docs/user-guide.md` 里，
> 各自独立、互不引用——你只需要读你要用的那一个。
>
> **动手前先看 [`docs/project-requirements.md`](docs/project-requirements.md)**：这是本目录所有硬性要求的台账
> （目录布局 L / 代码来源 S / 画质 Q / 可移植性 P / 文档 D / 同步 V，共 40 条），
> 末尾带自检清单。改代码、加方法、换相机都按它验收。

---

## 一、三个方法

| 目录 | 方法 | 代码来源 | 相机输出 | 板上是否重编码 | 2MP 耗时 |
|---|---|---|---|---|---|
| `kernel-capture-mjpg/` | ① 内核官方示例 + **MJPG 零转码**（默认方案） | Linux 内核 `capture.c` v5.10 | MJPG（相机已压缩） | **否** | 7.58 s |
| `kernel-capture-yuyv/` | ② 内核官方示例 + **YUYV → ffmpeg 编码** | 同一个 `capture.c` | YUYV 未压缩像素 | 是（唯一一次有损） | 10.41 s（**16MP 档实测取不到帧**） |
| `ffmpeg-cli/` | ③ **纯 ffmpeg 命令**（零编译） | 系统包 ffmpeg 4.2.7 | MJPG | **否**（`-c:v copy`） | 4.9 s／常开流 **35 ms** |

三个方法都是"开流 → 收若干帧 → 留一帧 → 关流"。**UVC 相机没有"拍一张"的原子操作**，
所以拿到的永远是流里的一帧静止图像，不是录像。

---

## 二、目录结构

```
check_cam_uvc/
├── README.md                        ← 本文件（只做索引与选择）
├── docs/
│   ├── project-requirements.md             ← **要求台账**：目录布局/代码来源/画质/可移植性/文档/同步 + 自检清单
│   ├── method-comparison-and-history.md             ← 三个方法的本质区别、1129 是什么、删掉了什么、旧路径对照
│   ├── focus-lock-and-per-device-calibration.md         ← **锁焦怎么做**：四个实测事实/learn+apply 三步/何时必须重标/多台相机存档
│   └── uvc-technical-design-and-handover.md  ← 完整技术方案（硬件实测/方案对比/踩过的坑/接入主工程的设计）
├── kernel-capture-mjpg/             方法①（自包含：脚本 + 源码 + photo/）
│   ├── docs/{user-guide, maintenance-guide, sources-and-patches}.md
│   ├── build.sh  src/  src_orig/  patches/
│   ├── focus_set.sh  grab_stream.sh  grab_frame.sh  uvc_keep.py   ← 焦距三件套（L-11）
│   ├── bench.sh                     ← 本方法参数记录/基准（L-12）
│   ├── scripts-parameters.md        ← 本目录全部脚本的参数手册（L-05）
│   └── photo/<YYYYMMDD_HH>/<时间戳>_mjpg[-stream].jpg   ← 本方法成片（L-08）
├── kernel-capture-yuyv/             方法②（结构同上）
├── ffmpeg-cli/                      方法③
│   ├── docs/{user-guide, maintenance-guide}.md
│   ├── stream.sh                    ← 常开流引擎（被 grab_stream.sh 调用，不直接用）
│   ├── focus_set.sh  grab_stream.sh  grab_frame.sh  ← 焦距三件套（L-11）
│   ├── bench.sh  scripts-parameters.md
│   └── photo/<YYYYMMDD_HH>/<时间戳>_ffmpeg[-stream].jpg
├── _history/                        旧脚本快照 + legacy-scripts_20261209/（已下线脚本）+ samples_20261130/
└── verify_csdn/                     四篇文章的验证工程（各方法 photo/ + out/）
```

> 2026-12-09 起：根目录不再有 `photo/` 与 `samples/`。成片跟着方法走，方法目录整份搬到任何地方都能继续出图。

---

## 三、上手前只做一件事：确认相机支持什么档位

```bash
lsusb | grep -i -E 'camera|video|Microdia|Sonix'
ls -l /dev/video*
ffmpeg -hide_banner -f v4l2 -list_formats all -i /dev/video0
```

第三条是 **ffmpeg 自带的枚举**（官方工具，不需要额外装包），会打印这个相机支持的
`Compressed: mjpeg` 与 `Raw: yuyv422` 两行档位表。看一眼就知道：

- `mjpeg` 那行有没有你想要的档位 → 有就用方法① 或 ③；
- `Raw: yuyv422` 那行最高到多少 → 决定方法②能不能用（16MP 相机基本只有 640×480 或没有）。

### 顺带说清 `v4l-utils` 是什么、归哪个方法

**它不属于任何一个取图方法，是板子上的诊断工具集**（官方用户态包，主程序 `v4l2-ctl`）。
它不做取图，只回答"相机现在是什么状态"：

| 用它看什么 | 命令 | 什么时候需要 |
|---|---|---|
| 相机上报的所有档位（含每个档位的帧率区间） | `v4l2-ctl --list-formats-ext` | 换相机、怀疑"最大档是插值假档位"时 |
| 相机有哪些可调项（曝光模式、对焦模式、亮度…） | `v4l2-ctl --list-ctrls` | 想看 16MP 相机自动对焦开没开 |
| 读某一项当前值 | `v4l2-ctl --get-ctrl=focus_automatic_continuous` | 确认对焦是否自动（本工程**不控制**它） |
| 抓一张（emergency 用） | `v4l2-ctl --stream-mmap --stream-count=1 --stream-to=x.jpg` | 只做交叉验证，不作为产线取图 |

当前板端**没装**（`dpkg -l | grep v4l` 为空）。不装不影响三个方法出图——
档位枚举用 `ffmpeg -f v4l2 -list_formats all` 就够，那是 ffmpeg 自带的，不需要额外包。
要用 `v4l2-ctl` 就 `sudo apt install v4l-utils`（装包需先确认，见要求 S-05）。

---

## 四、怎么选

| 你的情况 | 用哪个 |
|---|---|
| 日常采图、要稳、要可追溯的来源 | **方法①**（默认） |
| 16MP 等高像素相机 | 方法① 或 ③（YUYV 带宽不够，方法②不可用） |
| 只有 2MP 相机、要最清晰的一档 | 方法② |
| 新板子/新环境，没编译器或不想编译 | 方法③（纯 ffmpeg，零编译） |
| 要连拍、要低延迟（每张 0.3~0.8 s） | 三个方法都行：`grab_stream.sh start` 后反复 `photo` |
| 换相机后先摸清档位 | 上面第三节那条 ffmpeg 命令（装 `v4l-utils` 则用 `v4l2-ctl --list-formats-ext`） |
| **16MP 相机刚插上，想马上出图** | **方法①，零参数**：`cd kernel-capture-mjpg && ./build.sh && ./grab_frame.sh` |

### 16MP 相机接上后：要不要改代码？

**不用改代码、不用改参数、不用重编译（只有第一次要 `./build.sh`）。** 方法① 已经把 16MP 当成正常输入处理：

| 环节 | 自动行为 |
|---|---|
| 分辨率 | `--width auto` 枚举相机最大 MJPG 档（4608×3456 会自动命中） |
| 帧数 | 按像素量定初值（≥8MP 取 24），抓完量耗时，不足 2.5 秒自动加抓 |
| 校验阈值 | `--min-size auto` = `W×H/400` ≈ 40 KB（固定 10 KB 对 16MP 等于没校验） |
| 切帧 | 流式 `tail\|head`，1.5 MB 一帧也是毫秒级（旧版 `dd bs=1` 会慢 1~3 秒） |
| 内存 | 24 帧 × 约 2 MB ≈ 48 MB，`/dev/shm` 3.8 G 够 |

三个方法在 16MP 下的分工：

| 方法 | 16MP 可用性 | 说明 |
|---|---|---|
| ① kernel-capture-mjpg | **可以，且是推荐路径** | 零参数；约 10~20 s；输出 1.2~1.7 MB/张 |
| ② kernel-capture-yuyv | **物理不可行** | 16MP YUYV = 31.9 MB/帧，USB2 上限 24 MB/s；脚本会先打告警再抓，看到告警就换① |
| ③ ffmpeg-cli | 可以 | 与①同源同质（`-c:v copy`）；常开流首张 5.8~7.3 s，之后每张 0.28 s；16MP 常驻内存约 2 GB |

**唯一需要你动手的情况**：相机上报的"最大档"是插值出来的假档位（有些廉价模组会这么干）。
判断方法：拿 16MP 拍一张，放大看细节是不是比 1080p 明显更细；若发糊，用 `--width/--height` 显式指定真档位。

---

## 四之一、每个方法目录都有「焦距三件套」（L-11）

```sh
./focus_set.sh status                     # 相机身份 / 当前焦点值 / 本机存档值
./grab_stream.sh start --size 4656x3496   # 先起 16MP 常开流，让 AE/AF 收敛
./focus_set.sh scan 380 470 10            # 流内逐档扫，16MP 每档约 1.8 s
./focus_set.sh set 410                    # 设到峰值
./grab_stream.sh photo                    # 拍一张目检（16MP 约 0.8 s，流不关）
./focus_set.sh save 螺纹特写               # 满意就把当前值存进 focus_profiles.conf
./grab_stream.sh stop
```

规则（已写进 `docs/project-requirements.md` 的 L-11 / Q-08）：

- `grab_stream.sh` 与 `grab_frame.sh` **启动时自动按相机身份套用存档值**，脚本里不硬编码数字；
- 没有存档时保持相机自动对焦，并打印提醒，不会静默用一个错值；
- 每次取图都会打印**中心区 sobel**，与存档参考值差 >40% 说明工作距离变了，要重标。

---

## 四之三、每个方法目录都有 `bench.sh`（参数记录，用来选方法）

```sh
cd kernel-capture-mjpg && ./bench.sh                  # 默认两档 × 3 次
cd kernel-capture-yuyv && ./bench.sh
cd ffmpeg-cli          && ./bench.sh
```

每个方法都会往自己的 `photo/bench.csv` 追加同样字段的一行：

```
ts,method,size,elapsed_s,bytes,bpp,sobel,cpu_pct,rss_kb,file
```

| 字段 | 含义 | 怎么用 |
|---|---|---|
| `elapsed_s` | 整个 `grab_frame.sh` 的墙钟耗时 | 判断"能不能接受这个节拍" |
| `bytes` / `bpp` | 体积与比特每像素 | 判断压缩狠不狠（16MP 档只有 0.64 bpp，比 8MP 的 0.94 更狠） |
| `sobel` | 中心 1/2 区域灰度锐度 | **只在同分辨率之间比**；跨档比会误判 |
| `cpu_pct` / `rss_kb` | 采集进程树的平均 CPU 与内存峰值 | 决定能否常驻（③ 16MP 约 2 GB，① 只有 78 MB） |

三张 CSV 并起来看，再结合 `photo/` 里的成片肉眼复核，就能定"这批活该用哪个方法"。

---

## 四之二、三个方法统一入口：`grab_frame.sh`（一张）与 `grab_stream.sh`（连拍）

每个方法目录只有两个取图入口：`grab_frame.sh`（拍一张）与 `grab_stream.sh`（连拍）。
做法是"起流 → 等 AE/AF 收敛 → 锁焦 → 从内存拷一帧"，所以既快又稳：首张 6~9 s，之后每张 0.3~0.8 s。

| 方法目录 | 拍一张 | 连拍 | 本相机实测（2026-12-09） |
|---|---|---|---|
| `kernel-capture-mjpg/` | `./grab_frame.sh` | `./grab_stream.sh start` → `photo` | 1080p 单张 8.5 s；16MP 首张 8.4 s、之后 0.74 s |
| `kernel-capture-yuyv/` | `./grab_frame.sh` | 同上 | 1080p 单张 10.4 s；16MP 抓不到帧（固件行为） |
| `ffmpeg-cli/` | `./grab_frame.sh` | 同上 | 1080p 单张 8.8 s；16MP 首张 5.8~7.3 s、之后 0.28 s |

```bash
cd /home/ztl/program/Check/check_cam_uvc

# 要一张（自动套用存档焦距，拍完自检 sobel）
./kernel-capture-mjpg/grab_frame.sh                    # 默认 4656x3496
./kernel-capture-mjpg/grab_frame.sh --size 1920x1080
./ffmpeg-cli/grab_frame.sh --size 4656x3496

# 要连拍（起一次流，之后每张只拷内存）
cd kernel-capture-mjpg
./grab_stream.sh start --size 4656x3496
./grab_stream.sh photo
./grab_stream.sh stop
```

**耗时与画质都由 `bench.sh` 记录**：每个方法跑完会在自己 `photo/bench.csv` 追加一行，
三张表可直接并排比较，再配合 `photo/` 里的成片肉眼复核，就能定这批活该用哪个方法（L-12）。

## 四之三、16MP 为什么看起来不如 5MP 清楚（已查实）

不是脚本的问题，是**相机固件在 16MP 档降低了 JPEG 质量**。直接解析各档成片的量化表（DQT）：

| 档位 | 文件体积 | 比特/像素 | JPEG 质量（量化表推算） | DC 系数 | 平均量化步长 |
|---|---|---|---|---|---|
| 4656×3496（16MP） | 1.09 MB | **0.56** | **≈ 64** | 11 | 41.2 |
| 3264×2448（8MP） | 753 KB | 0.79 | ≈ 82 | 5 | 20.3 |
| 2592×1944（5MP） | 517 KB | 0.86 | ≈ 82 | 5 | 20.3 |
| 1920×1080（2MP 相机） | 177 KB | 0.88 | ≈ 64 | 11 | 41.2 |

也就是说：**切到 16MP 时，相机把量化表粗了一倍**（平均步长 20.3 → 41.2），每像素可用码率少 35%。
原因大概率是模组内部编码器有输出码率上限，不愿为 16MP 付双倍码率。

另外两个次要因素：

1. **空放大**：把 16MP 降到 8MP 再升回 16MP，锐度只掉 8.7%（8MP 图降到 5MP 再升回只掉 4.8%），
   说明画面里真正高于 8MP 的细节很少——16MP 多出来的像素大多只是把同样的模糊采样得更细。
2. **USB 只有 480 Mbps**：`lsusb -t` 显示相机接在 USB2 hub 上，且相机自身是 USB2 设备（`version 2.00`），
   换到板子的 USB3 口也不会变快。想靠换口提速这条路不通。

**结论与建议**：

| 目标 | 做法 |
|---|---|
| 单像素干净、看起来清楚 | 用 **8MP 档**：`./kernel-capture-mjpg/grab_frame.sh --size 3264x2448`（Q82，0.79 bit/px） |
| 要最大总细节（远处的细小缺陷） | 用 16MP，但接受 Q64；必须锁焦（`grab_stream.sh start --focus apply`） |
| 要 16MP 且要干净 | 只能换相机（原生 USB3 + 更高码率），现有硬件做不到 |

## 五、画质：现在什么样，16MP 会什么样

同一台 2MP 相机（Sonix `0c45:636b`，1920×1080）、2026-12-01 实测：

| 方法 | 输出体积 | 亮度 YAVG | 比特/像素 | 重编码次数 | 画质定位 |
|---|---|---|---|---|---|
| ① MJPG 零转码 | 170~230 KB | 139.5~140.2 | 0.88 | 0 | 相机直出，一个比特没动 |
| ② YUYV→q2 | 337~490 KB | 145.2~145.5 | 1.89 | 1（源未压缩） | 本相机最清晰档，边缘/纹理更实 |
| ③ copy | 165~205 KB | 129~163 | 0.65~0.78 | 0 | 与方法①同源，差在"挑帧方式" |

**换成 16MP（4608×3456）的预期**：

| 方法 | 能不能拿到 16MP | 画质会怎样 | 主要代价 |
|---|---|---|---|
| ① | **能（推荐路径）** | 相机 16MP 直出什么样就是什么样，单帧约 1.2~1.7 MB；每像素压缩痕迹比 2MP 略重（总码率涨不过像素数） | 24 帧约 48 MB 内存盘；耗时约 10~20 s（都已自动，不用调参） |
| ② | **不能**（16MP YUYV = 31.9 MB/帧，USB2 上限约 24 MB/s） | 只能在 1080p 用，等于把 16MP 相机的分辨率丢掉 | 无意义 |
| ③ | **能** | 与方法①**同源同质**（`-c:v copy` 不碰像素） | 只占 1 帧内存（2~3 MB），耗时 4~6 s；连拍间隔受相机帧率限制 |

**成片怎么看**：三个方法各拍各的目录，不用猜哪张是谁拍的——

```bash
ls -l kernel-capture-mjpg/photo/   # 方法① 拍的
ls -l kernel-capture-yuyv/photo/   # 方法② 拍的
ls -l ffmpeg-cli/photo/            # 方法③ 拍的（含常开流，文件名带 -stream）
```

同一天同一场景各拍一张，直接进三个目录对比就行；文件名里带时间戳，能对上同一时刻。
想量化对比用这一条（同一张图的亮度/尺寸）：

```bash
ffprobe -v error -select_streams v:0 -show_entries stream=width,height -of csv=p=0 kernel-capture-mjpg/photo/*/*.jpg
```

一句话总结：**画质上限在相机固件，不在这些脚本里。** 三个方法里只有方法②对画质有影响（它多了一次板上编码，
但源头是未压缩数据，所以这一次编码是唯一一次有损）；①②③ 的高像素路线拿到的都是相机原始 JPEG 字节。

---

## 六、可移植性：每个方法目录都能单独搬走

三个方法目录都是**自包含**的（只有脚本、源码、补丁、文档），路径全部按 `dirname $0` 推导，
**没有任何写死的绝对路径**。整目录 `cp -r` 到板子任意位置（`/tmp`、U 盘挂载点）都能直接编译运行。

图片输出位置按四级规则推导（第 2~4 级都带"方法"这一层）：

| 情况 | 落到哪 |
|---|---|
| 给了 `--out <文件>` | 就用这个路径 |
| 设了环境变量 `UVC_PHOTO_ROOT` | `$UVC_PHOTO_ROOT/<方法>/<YYYYMMDD_HH>/` |
| 在本工程内运行 | `<方法目录>/photo/<YYYYMMDD_HH>/` |
| 单独搬走后运行 | 同上（路径跟着方法目录，不依赖工程根） |

`<方法>` 由脚本自己填，不需要你传：① 写 `mjpg/`，② 写 `yuyv/`，③ 写 `ffmpeg/`。
所以**三个方法的成片永远不会混在一个目录里**，打开 `kernel-capture-mjpg/photo/` 就全是方法①拍的。

---

## 七、已下线：为什么要删掉自写工具

2026-12-01 之前这里还有一个 `v4l2-tool/`——AI 自己写的 C++（800 行，直接操作 V4L2）。
**已删除**，理由：

1. 它没有官方出处。而本项目对取图代码的要求是"每一行都能溯源"，自写代码不满足；
2. 它做的事都有官方替代：

| 原来用它 | 现在用 |
|---|---|
| `--list` 枚举档位 | `ffmpeg -f v4l2 -list_formats all -i /dev/video0` |
| `--ctrl` 看自动对焦/曝光 | `v4l2-ctl --list-ctrls`（`v4l-utils` 包，官方用户态工具；当前板端未装，需要时 `sudo apt install v4l-utils`） |
| 不带参数抓一张 | `ffmpeg-cli/grab_frame.sh`（`-c:v copy`，零转码） |

代价只有一个：**没有它之后，"这张图偏亮"这件事不再由程序主动提示**，改为写在文档里
（见方法③使用手册第一节"为什么要等 3 秒"）。这个代价比"维护一份无出处的 800 行 C++"小。

---

## 八、当前状态（2026-12-01 实测）

- 测试相机：Sonix `0c45:636b`，UVC 1.00，2MP，`mjpeg`/`yuyv422` 最高都到 **1920×1080**；`/dev/video0` 采集、`/dev/video1` 元数据节点；**定焦**（未上报自动对焦控制项）。
- 板端工具链：gcc 9.4.0、ffmpeg 4.2.7（都已装，不需要联网）；`/dev/shm` 3.8 G、内存 7.6 G。
- **16MP 相机已购买、未上板**：三个方法都不需要改源码，插上后先跑第三节那条 ffmpeg 枚举命令，再按各自的"16MP"小节核对实测值。
- 对焦策略：**程序不控制对焦**，交给相机固件；需要看状态时用 `v4l2-ctl --list-ctrls`。
- 接入主工程 `check_test`（`UvcCameraDevice`）**尚未实施**，设计见 `docs/uvc-technical-design-and-handover.md` 第 11 节。
