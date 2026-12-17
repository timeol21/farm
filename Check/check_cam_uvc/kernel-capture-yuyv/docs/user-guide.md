# 方法②使用手册 — 内核官方 `capture.c` + YUYV + ffmpeg 编码

> 本文件自成一体：只讲这一个方法。看完照着敲就能出图，不需要先看别的目录。

---

## 一、这个方法是什么

**内核官方示例抓相机的未压缩像素（YUYV），挑出曝光合适的一帧，再交给 ffmpeg 编码成 JPEG。**

| 项 | 内容 |
|---|---|
| 取图程序 | `capture.c`，同方法①，出自 Linux 内核文档（v5.10），许可为"可自由使用与分发" |
| 改了什么 | 只有 4 处常量 + 1 个 `-s WxH` 参数（见 `sources-and-patches.md`），主流程未动 |
| 编码 | ffmpeg 4.2.7（板端系统包），`-q:v 2` |
| 输出格式 | 板上编码的 JPEG，色度 4:2:2（`yuvj422p`，与源数据一致） |

### 这里"原始"到什么程度

相机在 YUYV 模式下吐的是**未压缩的原始像素**（每像素 2 字节，亮度全采、色度 2:1 采样），
中间没有任何有损压缩。所以这条链路的知识链最短：

```
相机传感器 → 相机内 ISP → YUYV 裸像素（未压缩）→ 板上 ffmpeg 编码 JPEG
```

代价就是数据量：1920×1080 一帧 = `1920×1080×2` = **3.95 MB**。这也是它做不了高像素的根因。

### 相机是"流"设备

和所有方法一样：开流 → 收 N 帧 → 只留 1 帧 → 关流。**拿到的是静止图像，不是录像。**

### 为什么要收 24 帧

自动曝光开流后要 20+ 帧才收敛（实测：帧1=236 → 帧24=133），所以取帧前必须留够 `--warm` 秒。
裸帧按固定帧长 `W×H×2` 切出后再交给 ffmpeg 编码。

---

## 二、启动（编译，只在本目录内操作）

```bash
# 1. 进到本方法目录
cd kernel-capture-yuyv

# 2. 编译（gcc 一条命令，不用 cmake、不用联网）
./build.sh

# 3. 抓一张（默认 1920x1080）
./grab_frame.sh
```

运行期依赖 ffmpeg（板端已装 4.2.7），编译期不需要它的头文件。确认一下：

```bash
ffmpeg -version | head -1
ffmpeg -hide_banner -filters | grep signalstats    # 测亮度用的滤镜
```

---

## 三、两个入口，按需选

```bash
./grab_frame.sh                       # 拍一张：起流→等 warm→锁焦→取一张→关流（默认 1920x1080）
./grab_frame.sh --size 640x480        # 低分辨率快速试机
./grab_frame.sh --min-sharp 30        # 锐度不达标返回非 0，不交付软片

./grab_stream.sh start --size 1920x1080   # 起常开流（自动套用存档焦距）
./grab_stream.sh photo                    # 之后每张只从内存拷一帧
./grab_stream.sh stop
```

**不要指望本方法拍高像素**：16MP/8MP 的真实表现见下一节。
换档位一律用 `--size WxH`。

最后一行单独打印图片绝对路径：`OUT=$(./grab_frame.sh | tail -1)`。

## 三之二、本方法在高像素档的真实表现（2026-12-03 实测）

| 档位 | 结果 |
|---|---|
| 4656×3496（32.5 MB/帧） | **稳定失败**：8.3 s 后 `select timeout`，相机不出帧 |
| 3264×2448（15.9 MB/帧） | 约一半概率成功，约 10 s 出图；该档仅 ~1 fps，**自动对焦常来不及锁死** |
| 2592×1944（10 MB/帧） | 该档 `select timeout`（相机不认这个 YUYV 组合） |
| 1920×1080（3.95 MB/帧） | 稳定，约 9 s，锐度 27+（2MP 相机）/ 27.5（16MP 相机降档） |

结论：**方法② 只在 1080p 可靠**；高像素档要么取不到帧，要么对焦没锁死。
16MP 请走方法①（`../kernel-capture-mjpg/grab_frame.sh`）或方法③（`../ffmpeg-cli/grab_frame.sh --size 4656x3496`）。



---

## 四、参数（只列常用，全量见 `scripts-parameters.md`）

`grab_frame.sh`：

| 参数 | 默认 | 说明 |
|---|---|---|
| `--size <WxH>` | `1920x1080` | 必须是相机支持的 YUYV 档位；`ffmpeg -list_formats all -i /dev/video0` 可列出 |
| `--warm <秒>` | `6` | 起流后等多久再取帧（AE 约 1.5~2.5 s 收敛） |
| `--focus <N\|auto>` | `apply` | 用存档焦距锁焦 / 锁到指定值 / 交给相机 |
| `--min-sharp <N>` | `0` | 中心区 sobel 下限，低于它返回 `5`（图仍落盘，不删）；`0` = 不判定 |
| `--quality <N>` | `2` | ffmpeg `-q:v`（1 最好、31 最差）。q=1 实测会被钳位，无增益 |
| `--out <文件>` | 自动 | 指定输出路径 |
| `--keep-stream` | 关 | 取完不关流 |
| `--dev <节点>` | `/dev/video0` | 采集节点 |

`grab_stream.sh`：`start [--size WxH] [--focus N|auto] [--warm 秒]` / `photo [--out 文件] [--min-sharp N]` / `status` / `stop`。

返回码：`0` 成功 / `1` 参数错 / `2` 抓图失败 / `3` 设备被占用 / `4` 档位不支持 / `6` ffmpeg 编码失败 / `7` 锐度未达标。

常用组合：

```bash
./grab_frame.sh --size 1920x1080 --warm 4     # 快一点
./grab_frame.sh --quality 1                   # 实测无增益，一般不用
./grab_frame.sh --focus auto                  # 不锁焦
./grab_stream.sh start --size 640x480         # 低分辨率连拍（开流只要 0.65 s）
```

---

## 五、输出位置

| 情况 | 路径 |
|---|---|
| 给了 `--out` | 就用你给的路径 |
| 设了 `UVC_PHOTO_ROOT` | `$UVC_PHOTO_ROOT/<YYYYMMDD_HH>/<时间戳>_yuyv-stream.jpg` |
| 默认 | `<本目录>/photo/<YYYYMMDD_HH>/` |

---

## 五之二、对焦锁定

本目录同样提供 `focus_set.sh` / `grab_stream.sh` / `grab_frame.sh`，用法与其它两个方法完全一致：

```sh
./focus_set.sh status
./grab_stream.sh start --size 1920x1080   # 本方法只在 1080p 能稳定锁焦
./focus_set.sh scan 380 470 10            # 流内逐档扫，每档约 1 s
./focus_set.sh set 425
./grab_stream.sh photo
./focus_set.sh save 1080p机位
./grab_stream.sh stop
```

但**本方法的锁焦只在 1080p 有意义**：4656×3496 与 3264×2448 两档要么 `select timeout`
要么帧率仅约 1 fps，等不到对焦收敛。要在高像素档锁焦，走 `kernel-capture-mjpg/`
或 `ffmpeg-cli/` 的常开流。原理见根目录 `docs/focus-lock-and-per-device-calibration.md`。

---

## 六、画质：现在什么样，16MP 会什么样

### 6.1 现在这台 2MP 相机（1920×1080，实测 2026-12-01）

| 项 | 值 |
|---|---|
| 端到端 | **10.41 s**（24 帧 + 挑帧 + 编码） |
| 输出体积 | 337 ~ 490 KB（随画面复杂度浮动） |
| 输出亮度 YAVG | **145.2** |
| 单帧比特/像素 | 1.89 bit/px |
| 色度采样 | `yuvj422p`（4:2:2），与 YUYV 源一致，无隐藏色度降采样 |
| 是否二次编码 | 是（但源是**未压缩**像素，所以这一次编码就是唯一一次有损） |

**这是本相机能做到的最清晰档**：比方法①的相机直出 JPEG 大一倍多（490 KB vs 229 KB），
细节（尤其边缘与纹理）更实。四组对比实验已确认 q=2 接近视觉透明、换 PNG 收益可忽略。

### 6.2 换成 16MP 相机（4608×3456）会怎样

**结论：这条方法在 16MP 上直接不可用，不是"画质差"，是"物理上取不到"。**

| 档位 | 一帧 YUYV 体积 | 5fps 需要的带宽 | USB2 上限（约 24 MB/s） |
|---|---|---|---|
| 1920×1080（2MP） | 3.95 MB | 19.8 MB/s | 勉强 |
| 3264×2448（8MP） | 15.2 MB | 76 MB/s | **不可能** |
| 4608×3456（16MP） | 31.9 MB | 160 MB/s | **不可能** |

所以 16MP 相机插上后，本方法只有两个选择：

1. 降到 1080p 用（此时画质 = 1080p 的 1.9 bit/px，比方法①的 1080p 清晰，但**丢掉了 16MP 的分辨率**）；
2. 不用本方法，改用方法① 或 ③ 拿 16MP。

换句话说：**16MP 相机的价值在分辨率，而本方法给不了 16MP** —— 这正是当初把 MJPG 零转码做成默认方案的原因。

> 相机实际支持的 YUYV 档位以 `ffmpeg -f v4l2 -list_formats all -i /dev/video0` 的 `Raw` 那一行为准。
> 当前这台 2MP 相机上报的 YUYV 最高档就是 1920×1080@5fps，已经贴着带宽极限。

**实测结论（2026-12-03，16MP 相机 4656×3496）**：该档位相机根本不出帧——
`./grab_frame.sh --size 4656x3496` 在 8.3 秒后报 `select timeout` 退出（rc=2）。
不是脚本算错，是相机在 YUYV 最大档没有实际可用带宽。**16MP 请用方法①（`../kernel-capture-mjpg/grab_frame.sh`）或方法③。**

现在的入口不再自动降档、也不再猜带宽，行为是确定的：`--size` 给什么档就试什么档，
拿不到帧就报 `[warn] no complete first frame ...` 并以非 0 退出（`select timeout` 来自内核，
不是脚本算错）。所以**看到 `select timeout` 直接换方法①，不要在本方法上继续加参数试**。

看到这段就说明**该换方法①了**，不是脚本坏了。16MP 相机的取图请走方法①，那里是零参数的。

---

## 七、排障（只列本方法会遇到的）

| 现象 | 处理 |
|---|---|
| `找不到抓图程序` | 没编译：`./build.sh` |
| `ffmpeg 编码失败`（rc=6） | `ffmpeg -version`；磁盘满；输出目录不可写 |
| `帧不完整：期望 4147200 字节，实得 ...` | 分辨率被驱动协商改了，或流中断：按枚举出的档位传 `--width/--height` |
| `流内无完整帧` | `/dev/shm` 太小或相机没出流：`UVC_TMPDIR=/tmp ./grab_frame.sh`；`dmesg \| tail` |
| 图片发白/过曝 | AE 未收敛：别用 `--no-auto-exposure`；`--count` ≥ 20 |
| 偏色 / 花屏 | `--keep-raw` 留裸帧，再 `ffmpeg -f rawvideo -pix_fmt yuyv422 -s 1920x1080 -i 裸帧 out.jpg` 单独复现 |
| 只有 640×480 不报错 | 该相机高分辨率档不支持 YUYV → 改用方法① |

编译细节、目录说明、输出清理、巡检 → 同目录 [`maintenance-guide.md`](./maintenance-guide.md)
代码出处与 diff → 同目录 [`sources-and-patches.md`](./sources-and-patches.md)

---

## 八、和别的方法的区别（只讲区别，不给命令）

| 对比项 | 本方法 | 方法①（kernel-capture-mjpg） | 方法③（ffmpeg-cli） |
|---|---|---|---|
| 相机输出什么 | **YUYV 未压缩** | MJPG（相机已压缩） | MJPG |
| 板上编码 | ffmpeg `-q:v 2`（唯一一次有损） | 无 | 无（`-c:v copy`） |
| 2MP 输出体积 | 490 KB | 229 KB | 约 200 KB |
| 16MP | **不可用（带宽）** | 可用 | 可用 |
| 适用 | 只有 2MP 相机、要最清晰 | 默认方案 | 不编译、要连拍 |
