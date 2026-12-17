# 方法①使用手册 — 内核官方 `capture.c` + MJPG 零转码

> 本文件自成一体：只讲这一个方法。看完照着敲就能出图，不需要先看别的目录。
> 取图入口：`grab_frame.sh`（拍一张）与 `grab_stream.sh`（连拍）。脚本参数逐条见同目录 `scripts-parameters.md`。

---

## 一、这个方法是什么

**用 Linux 内核自带的 camera 示例程序取图，拿到的就是相机自己编码好的 JPEG 字节，板上不碰一个像素。**

| 项 | 内容 |
|---|---|
| 取图程序 | `capture.c`，出自 Linux 内核文档 `Documentation/userspace-api/media/v4l/capture.c.rst`（v5.10，与本板内核 5.10.226 同代） |
| 许可 | 文件头原文：*"This program can be used and distributed without restrictions."* |
| 我们改了什么 | 只有 4 处常量与 1 个 `-s WxH` 参数（逐条 diff 见 `sources-and-patches.md`），主流程一行未动 |
| 编排 | `grab_stream.sh` / `grab_frame.sh`（POSIX shell + `uvc_keep.py`），只调用官方工具 + 比较数值，不含图像算法 |
| 输出格式 | 相机原始 JPEG（`V4L2_PIX_FMT_MJPEG` 缓冲区直接落盘） |

### 相机是"流"设备，这是理解一切的前提

UVC 相机**没有"拍一张照片"这个原子操作**。任何方法本质都是同一件事：

```
打开 /dev/video0 → 协商格式 → 申请缓冲区 → 开流 → 内核持续往缓冲区送帧
                                    ↓
              等 AE/AF 收敛（约 2~6 秒）→ 锁焦 → 从内存拷出最新一帧 → 关流
```

所以"拿到的是视频流吗"——**是流，但存下来的是其中一帧静止图像**，不是录像。

### 为什么必须等一段时间再取帧

相机开流后自动曝光（AE）要收敛一段时间，前面那些帧偏亮甚至全白。实测同一场景逐帧亮度：

```
帧 1: 236.5   帧 8: 232.5   帧12: 213.4   帧16: 185.2   帧20: 156.6   帧24: 133.0
```

关键结论：**AE 收敛看的是时间（约 1.5~2.5 秒），不是帧数。**
同一台相机，1080p 抓 60 帧用了 2.9 秒、640×480 抓 60 帧也用了 3.0 秒（帧率和分辨率无关），
而满帧率跑时 20 帧只有 0.67 秒，就拍到过曝帧（YAVG 194）。

所以现在两个入口都有 `--warm <秒>`（默认 6 s）：**起流后先等这么久，再取帧**。
16MP 自动对焦机型除曝光外还要等对焦搜索结束（实测前 30 帧 sobel 20.1→28.9 波动 40%，第 31 帧后才稳定），
光靠"多抓几帧再挑"是不可靠的，锁焦 + 时间等待才是可复现的做法。

### 为什么是"零转码"

相机在硬件里已经把这一帧压成 JPEG 了。`uvc_keep.py` 按 JPEG 的 `FF D8`（帧首）/`FF D9`（帧尾）
标记把这帧字节切出来，**原样写文件**。全流程没有解码、没有重编码，所以画质与相机直出**完全一致**，一个比特都没变。

---

## 二、启动（编译，只在本目录内操作）

```bash
# 1. 进到本方法目录
cd kernel-capture-mjpg

# 2. 编译（gcc 一条命令，不用 cmake、不用联网、不用第三方库）
./build.sh

# 3. 拍一张
./grab_frame.sh
```

`build.sh` 做的事：`gcc -O2 -Wall -o build/capture src/capture.c`。板端 gcc 9.4.0 实测 0 warning。

整个目录可以 `cp -r` 到板子任意位置（`/tmp`、U 盘挂载点都行）再 `./build.sh`，不需要改任何路径。

---

## 三、两个入口，按需选

```bash
./grab_frame.sh                        # 拍一张：起流→等 warm→锁焦→取一张→关流（默认 4656x3496）
./grab_frame.sh --size 1920x1080       # 换档位
./grab_frame.sh --min-sharp 30         # 锐度不达标就返回非 0，不交付软片

./grab_stream.sh start --size 4656x3496   # 起常开流（自动套用存档焦距）
./grab_stream.sh photo                    # 之后每张只是从内存拷一帧
./grab_stream.sh photo --out /tmp/a.jpg
./grab_stream.sh stop                     # 用完必须停，释放相机
```

**怎么选**：

| 场景 | 用 | 耗时（本相机实测） |
|---|---|---|
| 要一张就走 | `grab_frame.sh` | 1080p 约 9 s；16MP 约 11 s（含 warm） |
| 连拍 10 张以上 | `grab_stream.sh start` + 反复 `photo` | 首张 8.4 s，之后每张 0.74 s |
| 反复试焦距/参数 | `grab_stream.sh` + `focus_set.sh set` | 调完立即 `photo`，不用重起流 |

两个入口都会在最后一行单独打印图片绝对路径，所以可以：

```bash
OUT=$(./grab_frame.sh | tail -1)
```

**不要同时开两条流**：`grab_frame.sh` 会先检查是否已有常开流在跑，有就报错退出——
因为相机只能被一个进程独占。

---

## 四、参数（只列常用，全量见 `scripts-parameters.md`）

`grab_frame.sh`：

| 参数 | 默认 | 说明 |
|---|---|---|
| `--size <WxH>` | `4656x3496` | 取图分辨率，必须是 `ffmpeg -list_formats all` 枚举出的档位 |
| `--warm <秒>` | `6` | 起流后等多久再取帧（留给 AE/AF 收敛） |
| `--focus <N\|auto>` | `apply` | `apply` = 用存档焦距锁焦；`N` = 锁到指定值；`auto` = 交给相机 |
| `--min-sharp <N>` | `0` | 中心区 sobel 下限，低于它返回 `5`（图仍落盘，不删）；`0` = 不判定，只报数 |
| `--out <文件>` | 自动 | 指定输出路径 |
| `--keep-stream` | 关 | 取完不关流，后续可继续 `grab_stream.sh photo` |
| `--dev <节点>` | `/dev/video0` | 采集节点。`/dev/video1` 常是元数据节点，取不到图 |

`grab_stream.sh`：

| 子命令 | 作用 |
|---|---|
| `start [--size WxH] [--focus N\|auto] [--warm 秒]` | 常开流，自动套用存档焦距 |
| `photo [--out 文件] [--min-sharp N]` | 从内存拷一帧；会打印中心区 sobel |
| `status` | PID、当前格式、最近一帧时间 |
| `stop` | 停流并释放相机 |

返回码：`0` 成功 / `1` 参数错 / `2` 起流失败 / `3` 设备被占用 / `4` 档位不支持 / `7` 锐度未达标。

常用组合：

```bash
./grab_frame.sh --size 1920x1080 --warm 4        # 1080p，快一点
./grab_frame.sh --focus auto                     # 不锁焦，交给相机
./grab_frame.sh --focus 425 --size 4656x3496     # 临时锁到 425 试一张
./grab_stream.sh start --size 3264x2448          # 8MP 常开流（Q82，画面更干净）
```

---

## 五、输出位置

| 情况 | 路径 |
|---|---|
| 给了 `--out` | 就用你给的路径 |
| 设了 `UVC_PHOTO_ROOT` | `$UVC_PHOTO_ROOT/<YYYYMMDD_HH>/` |
| 默认 | `<本目录>/photo/<YYYYMMDD_HH>/<时间戳>_mjpg[-stream].jpg` |

本目录因此完全自包含：整份 `cp -r` 到别处，成片仍落在它自己的 `photo/` 下。

---

## 五之二、对焦：让"清楚的那个位置"固定下来

默认对焦交给相机（自动对焦自己找，充分收敛要 4~7 秒，且在多个深度共存的场景里可能挑错目标）。
要"开机就是这个焦距"，五步：

```sh
./focus_set.sh status                     # 相机身份 / 当前值 / 本机存档
./grab_stream.sh start --size 4656x3496   # 先起 16MP 常开流，让 AE/AF 收敛
./focus_set.sh scan 380 470 10            # 流内逐档扫，16MP 每档约 1.8 s
./focus_set.sh set 410                    # 设到峰值
./grab_stream.sh photo                    # 拍一张目检（流不关，焦点不动）
./focus_set.sh save 螺纹特写               # 满意就存进 focus_profiles.conf
./grab_stream.sh stop                     # 用完再关
```

> 为什么必须"先起流再扫"：`scan` 的旧做法是每档起一次 720p 短流，起流瞬间 AE 还没收敛，
> 实测同一区间会把峰值判到左边界（350），而流内扫得到正确峰值（410~440）。
> 16MP 拍照一定要用流内扫描的数字。

三条硬约束（违反就拿糊片）：

1. **每台相机各自标定一次**——`focus_absolute` 是马达位置（1~1023），不是焦距/厘米数，同型号个体之间不通用；
2. **锁焦必须在流内做**——流一停马达归位，间歇"起流拍一张再关流"实测 4 次只有 1 次拿到清晰帧；
3. **动了工作距离、换了相机或换了 USB 口，必须重标**。

原理、实测数据、失败排查见根目录 `docs/focus-lock-and-per-device-calibration.md`。

---

## 六、画质：现在什么样，16MP 会什么样

### 6.1 现在这台 2MP 相机（1920×1080，实测 2026-12-01）

| 项 | 值 |
|---|---|
| 端到端 | **7.09 s**（旧路径 60 帧 + 挑帧；新路径 8~9 s，画质等价） |
| 输出体积 | 170 ~ 230 KB（随画面复杂度浮动） |
| 输出亮度 YAVG | **139.9** |
| 单帧比特/像素 | 0.88 bit/px（相机固件给的压缩率） |
| 是否二次编码 | **否**（原始字节） |

### 6.2 16MP 相机（Sonix `0c45:636d`，4656×3496）

**结论：接上就能跑，一条命令，不改源码、不改参数、不用重编译。**

```bash
cd kernel-capture-mjpg
./build.sh              # 只有第一次需要
./grab_frame.sh         # 默认就是 4656x3496
```

实测（2026-12-09）：

| 项 | 值 |
|---|---|
| 端到端（含 6 s warm） | **11 s** |
| 输出体积 | 约 1.2 MB/张（0.6~0.8 bit/px） |
| 中心区 sobel | 35.8（同机位参考值） |
| 常开流首张 | 8.4 s，之后每张 **0.74 s** |

**如果只想快、不想等 warm**：`./grab_frame.sh --warm 2`（AE 可能没收敛，会偏亮）。
**如果拍出来糊**：先确认焦距对不对——`./focus_set.sh status`，再决定是否重扫。

> 16MP 档相机把 JPEG 量化表调粗了一倍（Q82→Q64，平均步长 20.3→41.2），
> 所以 16MP 单像素不如 8MP 干净。要"看着清楚"就用 `--size 3264x2448`。

---

## 七、排障（只列本方法会遇到的）

| 现象 | 处理 |
|---|---|
| `找不到抓图程序：.../build/capture` | 没编译：`./build.sh` |
| `设备正被占用` | 有常开流在跑：`./grab_stream.sh stop` |
| `capture 抓拍失败` | 相机没插/被占用/权限：`ls -l /dev/video*`；`sudo fuser -v /dev/video0` |
| `流内无 SOI(FF D8)，无有效帧` | 设备不支持 MJPG，或分辨率协商失败：换 `--size` 为枚举出的档位 |
| 图片整幅发白 | AE 没收敛：把 `--warm` 加到 8；别用 `--warm 1` |
| 图片糊 / 返回码 7 | 焦距不对或工作距离变了：`./focus_set.sh status`，必要时重新 `scan` + `save` |
| 输出分辨率不是你要的 | `-f` 是开关不是尺寸，脚本已用 `-f -s WxH`；手改脚本时别退回 `-f WxH` |

编译、目录说明、输出清理、巡检清单 → 同目录 [`maintenance-guide.md`](./maintenance-guide.md)
每一行代码的出处与 diff → 同目录 [`sources-and-patches.md`](./sources-and-patches.md)
每个参数怎么调 → 同目录 [`scripts-parameters.md`](./scripts-parameters.md)
