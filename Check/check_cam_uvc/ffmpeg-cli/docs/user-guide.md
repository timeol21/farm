# 方法③使用手册 — 纯 ffmpeg 命令行（零编译，零转码）

> 本文件自成一体：只讲这一个方法。看完照着敲就能出图，不需要先看别的目录。

---

## 一、这个方法是什么

**把板端已装的 ffmpeg（Ubuntu 官方包 4.2.7）当拍摄工具，一行命令出图。不写 C、不编译、不解码。**

| 项 | 内容 |
|---|---|
| 工具 | `ffmpeg` —— 系统包，`ffmpeg -version` 显示 4.2.7 |
| 取图方式 | ffmpeg 的 v4l2 输入：`-f v4l2 -input_format mjpeg -i /dev/video0` |
| 是否重编码 | **否**。用 `-c:v copy`，相机编码好的 JPEG 字节原样搬运 |
| 两个入口 | `grab_frame.sh`（拍一张，约 9 s）／`grab_stream.sh`（常开流，之后每张约 0.28 s）；`stream.sh` 是它的底层引擎 |

### 为什么"零编译"也算一种方法

方法①②都要先 `gcc` 编译。换一台机器、换一个架构（x86 WSL → aarch64 板子）就得重编。
这个方法什么都不用编：**插上相机、有 ffmpeg、就能拍**。适合应急、验图、临时采几张。

### 相机是"流"设备

UVC 相机没有"拍一张"的原子操作。ffmpeg 的做法是：开流 → 连续把帧写到同一个文件（覆盖）→ 到时间就退出，
**留下的最后一个文件就是一张照片**。所以：

- `grab_frame.sh` 起流、等到 `--warm` 秒、锁焦、把最后一帧拷走 —— 存的是静止图像，不是录像；
- `grab_stream.sh` 让 ffmpeg 一直跑，你随时把"最新一帧"拷走。

### 为什么要等 3 秒

自动曝光开流后要 20 多帧才收敛。实测同一场景：

```
-t 1s → YAVG 181（偏亮）     -t 2s → YAVG 157（仍偏亮）
-t 3s → YAVG 129（收敛）     -t 4s → YAVG 130（稳定）
```

所以现在的入口用 `--warm` 表达同一件事，默认 6 秒（比 3 秒更保险，含对焦收敛）。

---

## 二、启动（不用编译，只检查依赖）

```bash
# 1. 进到本方法目录
cd ffmpeg-cli

# 2. 检查依赖（三个都在就能用，缺一个都不用装别的软件包，看下面说明）
ffmpeg -version | head -1
ffmpeg -hide_banner -devices | grep v4l2
ls -l /dev/video*

# 3. 拍一张
./grab_frame.sh
```

没有编译步骤，也没有 `build/` 目录。整个目录 `cp -r` 到任何地方都能直接跑。

---

## 三、两个入口，按需选

```bash
./grab_frame.sh                          # 拍一张：起流→等 warm→锁焦→取一张→关流（默认 4656x3496）
./grab_frame.sh --size 1920x1080         # 1080p
./grab_frame.sh --min-sharp 30           # 锐度不达标返回非 0，不交付软片

./grab_stream.sh start --size 4656x3496  # 起常开流（自动套用存档焦距）
./grab_stream.sh photo                   # 之后每张约 0.28 s
./grab_stream.sh stop                    # 用完必须停，释放相机
```

**为什么不再用"起流 2 秒就拍"**：实测起流 2 秒就取帧，锐度只有 18.9~20.8（对焦没锁）；
预热到 4 秒以上稳定在 27.8。`--warm`（默认 6 s）+ 锁焦把这件事变成确定的，不再靠轮询猜。

## 三之二、底层 `stream.sh`（引擎，一般不直接用）

`grab_stream.sh` 内部就是调用它，`--focus apply` 之后取帧才带锁焦。直接用它不会自动套用存档焦距：

```bash
./stream.sh start          # 起流（等首帧 + 等 3 秒让 AE 收敛）
./stream.sh status         # 在跑吗、最新帧多大、是否完整
./stream.sh photo          # 把最新帧拷出来，约 35 ms
./stream.sh stop           # 停流，释放 /dev/video0
```

| 子命令 | 参数 | 说明 |
|---|---|---|
| `start` | `--dev / --width / --height / --wait N` | `--wait` 默认 3 秒 |
| `status` | — | PID、最新帧大小与时间、尾部是否有 `FFD9` |
| `photo` | `--out` | 带完整性重试（最多 50 次 × 20 ms） |
| `stop` | — | 先 TERM 等 2 s，不退再 KILL |

运行态文件固定在 tmpfs，任何目录调用都能找到：

```
/dev/shm/uvc_stream.jpg    最新一帧
/dev/shm/uvc_stream.pid    进程号
/dev/shm/uvc_stream.log    ffmpeg 日志（起流失败看这个）
```

---

## 四、输出位置

| 情况 | 路径 |
|---|---|
| 给了 `--out` | 就用你给的路径 |
| 设了 `UVC_PHOTO_ROOT` | `$UVC_PHOTO_ROOT/<YYYYMMDD_HH>/` |
| 默认 | `<本目录>/photo/<YYYYMMDD_HH>/` |

常开流连拍的文件名带毫秒（同毫秒撞名再补序号），不会互相覆盖。

---

## 五之二、对焦：让"清楚的那个位置"固定下来

默认对焦交给相机（自动对焦自己找，充分收敛要 4~7 秒）。要"开机就是这个焦距"，用本目录的 `focus_set.sh`：

```sh
./focus_set.sh status                     # 相机身份 / 当前值 / 本机存档
./grab_stream.sh start --size 4656x3496   # 先起 16MP 常开流，让 AE/AF 收敛
./focus_set.sh scan 380 470 10            # 流内逐档扫，16MP 每档约 1.8 s
./focus_set.sh set 410                    # 设到峰值
./grab_stream.sh photo                    # 拍一张目检（流不关）
./focus_set.sh save 螺纹特写               # 满意就存进 focus_profiles.conf
./grab_stream.sh stop
```

三条硬约束（违反就拿糊片）：

1. **每台相机各自标定一次**——`focus_absolute` 是马达位置（1~1023），不是焦距/厘米数，同型号个体之间不通用；
2. **锁焦必须在流内做**——流一停马达归位，间歇"起流拍一张再关流"实测 4 次只有 1 次拿到清晰帧；
3. **动了工作距离、换了相机或换了 USB 口，必须重标**。

原理、实测数据、失败排查见根目录 `docs/focus-lock-and-per-device-calibration.md`。

---

## 五、画质：现在什么样，16MP 会什么样

### 5.1 现在这台 2MP 相机（1920×1080，实测 2026-12-01）

| 项 | 值 |
|---|---|
| `grab_frame.sh`（旧路径 3 秒取末帧的口径） | **4.2 ~ 4.9 s**，165~200 KB，YAVG 129~133；新入口含 warm 约 9 s，画质更稳 |
| `grab_stream.sh photo` | **35 ~ 70 ms/张**（含 shell 与完整性校验；纯 `cp` 拷贝本身 2~4 ms）；16MP 实测 0.28 s |
| 单帧比特/像素 | 约 0.65 bit/px |
| 是否二次编码 | **否**（`-c:v copy`） |

### 5.2 换成 16MP 相机（4608×3456）会怎样

**结论：能拿到 16MP，画质与方法①完全同源（都是相机原始 JPEG 字节），差别只在内存与耗时。**

- **画质**：`-c:v copy` 不碰像素，所以 16MP 下拿到的就是相机 16MP 直出，**不增不减**。
  与 2MP 相比：分辨率涨 7.7 倍、单帧约 1.2~3 MB；每像素压缩痕迹会略重（相机总码率涨不过像素数）。
- **耗时**：`grab_frame.sh` 是"等 `--warm` 秒再取一帧"，与像素数几乎无关（不像旧方法①要逐帧解码测亮度），
  实测 **5.8~7.3 s**，主要多的是写盘与 USB 传输时间。
- **内存**：只需要 1 帧的空间（覆盖写同一文件），**约 2~3 MB**，远小于方法①的 60 帧缓冲。
  这是 16MP 下本方法的隐性优势。
- **连拍**：`stream.sh` 在 16MP 下带宽需求约 6~15 MB/s（5fps），USB2 够；
  若相机 16MP 只给 1~2 fps，`photo` 的"最新一帧"间隔就会变长，脚本本身不用改。

> 16MP 上板后要实测两件事：① `ffmpeg -f v4l2 -list_formats all -i /dev/video0` 的真实最大档；
> ② 单帧体积与 3 秒是否还够 AE 收敛（不够就 `--seconds 4`）。

**2026-12-03 16MP 实测（Sonix 0c45:636d，4656×3496）**：常开流预热 ≥4 s 后，成片锐度 sobel
**27.8**，与 2MP 相机（27.3）同级；`photo` 单张 **39~75 ms**（含 shell 与完整性校验）。
但**预热不足会明显发虚**：起流 2 s 就拍，锐度只有 18.9~20.8（相机自动对焦还没锁定）。
所以 `start --warm` 至少给 4，稳妥给 6；要批量连拍用 `grab_stream.sh start --size 4656x3496`，它起流即锁焦。

**16MP 接上后直接跑（不用改参数）**：

```bash
cd ffmpeg-cli
./grab_frame.sh --size 4656x3496      # 起流→等 warm→锁焦→取一张→关流
```

如果相机在 16MP 下只给 1~2 fps，3 秒只有 3~6 帧：AE 按**时间**收敛（约 1.5~2.5 秒），
wall-clock 上 3 秒已经够，所以不必因为"帧数少"去加长；只有实际拍出来偏亮才加：

```bash
./grab_frame.sh --warm 8             # 偏亮时把预热加长
```

---

## 六、排障（只列本方法会遇到的）

| 现象 | 处理 |
|---|---|
| `ffmpeg 抓拍失败` | 相机被占用/不支持该档/权限：先 `./stream.sh stop`；看档位；`ls -l /dev/video*` |
| `无法自动探测分辨率` | `ffmpeg -f v4l2 -list_formats all -i /dev/video0` 看真实档位，或用 `--width/--height` |
| 出来的图全黑 | `--seconds` 太小，AE 还没开始爬（实测 1 秒时 YAVG 181，0 秒时更黑） |
| 出来的图偏亮 | `--seconds` 加大到 4 |
| `拿到的不是完整 JPEG（半帧）` | 再跑一次；频繁出现多为带宽/线缆问题 |
| 起流后别的方法报"设备忙" | 常开流占着 `/dev/video0`：`./stream.sh stop` |
| `photo` 报 50 次重试失败 | 看 `/dev/shm/uvc_stream.log`；相机可能掉线，重插后 `start` |
| 连拍覆盖了前一张 | 旧版文件名只到秒；确认用的是当前版本（带毫秒） |

依赖检查、目录说明、清理、巡检 → 同目录 [`maintenance-guide.md`](./maintenance-guide.md)

---

## 七、和别的方法的区别（只讲区别，不给命令）

| 对比项 | 本方法 | 方法①（kernel-capture-mjpg） | 方法②（kernel-capture-yuyv） |
|---|---|---|---|
| 要编译吗 | **不用** | 要（gcc） | 要（gcc） |
| 输出字节 | 相机原始 JPEG | 相机原始 JPEG | 板上编码（YUYV→q2） |
| 挑帧 | 不挑，按秒数取最后一帧 | 按亮度挑，最稳 | 按亮度挑 |
| 2MP 耗时 | 4.2~4.9 s（一次性）/ 35 ms（常开流） | 7.58 s | 10.41 s |
| 16MP | 可用，内存最省 | 可用，需约 120 MB 缓冲 | 不可用（带宽） |
| 相机占用 | 常开流会**独占** | 用完即释放 | 用完即释放 |
