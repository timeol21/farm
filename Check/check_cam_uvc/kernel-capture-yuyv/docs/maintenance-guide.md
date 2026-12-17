# 方法②维护手册 — 内核官方 capture.c + YUYV + ffmpeg 编码

---

## 一、编译

```bash
cd /home/ztl/program/Check/check_cam_uvc/kernel-capture-yuyv
./build.sh            # gcc -O2 -Wall -o build/capture src/capture.c
./build.sh clean      # 删掉 build/ 重来
```

只有 gcc + Linux 头。`ffmpeg` 是**运行期**依赖（系统已装 4.2.7），编译不需要它的头文件。

| 依赖 | 谁用 | 缺了会怎样 |
|---|---|---|
| gcc | 编译 | 编不了 |
| ffmpeg（含 signalstats 滤镜） | 运行：测亮度 + 编码 | 选帧失效（退化为取末帧）、编码直接失败（rc=6） |


检查 ffmpeg 有这个滤镜：

```bash
ffmpeg -hide_banner -filters | grep signalstats
```

---

## 二、目录里每个文件是干什么的

| 文件 | 作用 | 改了会怎样 |
|---|---|---|
| `build.sh` | 编译入口 | — |
| `grab_frame.sh` / `grab_stream.sh` | 取图入口：起流 → 锁焦 → 取帧 → ffmpeg 编码 → 落盘 | 平时只加参数 |
| `focus_set.sh` | 设/扫/存焦距（写 `focus_profiles.conf`） | 只加参数 |
| `uvc_keep.py` | 常开流的"最新帧"保持器 | 改它等于改取帧逻辑，谨慎 |
| `bench.sh` | 参数记录与基准（写 `photo/bench.csv`） | 只加参数 |
| `src/capture.c` | 内核官方示例 + 本方法补丁（YUYV、1920×1080、`-s` 传参、超时 8 s） | 改它要重新 `./build.sh` |
| `src_orig/capture.c` | 内核 v5.10 原文 | **只读**，用于 diff |
| `patches/0001-*.patch` | 常量补丁：分辨率 1920×1080、超时 2 s→8 s | 仅文档 |
| `patches/0003-*.patch` | 新增 `-s WxH` | 仅文档 |
| `build/capture` | 编译产物 | 可删，重编恢复 |

---

## 三、输出位置与磁盘（本方法特殊）

本方法的中间产物很大：**1920×1080 YUYV 一帧 3.95 MB，24 帧约 95 MB**。

```bash
df -h /dev/shm              # 先确认内存盘够大
ls -l /dev/shm/uvc_*        # 异常中断后的残留
rm -f /dev/shm/uvc_*
```

内存盘不够时（会报 `流内无完整帧` 或写文件失败），改用磁盘：

```bash
UVC_TMPDIR=/tmp ./grab_frame.sh
```

成品图默认在 `<方法目录>/photo/<YYYYMMDD_HH>/`，单张约 250 KB：

```bash
du -sh photo/*
find photo -type f -name '*.jpg' -mmin +120 -delete   # 清两小时前的
```

---

## 四、排障表

| 现象 | 原因 | 处理 |
|---|---|---|
| `找不到抓拍程序` | 没编译 | `./build.sh` |
| `ffmpeg 编码失败`（rc=6） | ffmpeg 没装 / 磁盘满 / 输出目录不可写 | `ffmpeg -version`；`df -h`；换 `--out` |
| `帧不完整：期望 4147200 字节，实得 ...` | 分辨率被驱动协商改了，或流中途断了 | `--list` 查真实档位；按档位传 `--width/--height` |
| `流内无完整帧` | `/dev/shm` 太小，或相机没出流 | `UVC_TMPDIR=/tmp`；`dmesg \| tail` |
| 图片发白/过曝 | **AE 未收敛**，不是环境光 | 别用 `--no-auto-exposure`；`--count` ≥ 20；`--target-luma` 调低 |
| 颜色不对 / 花屏 | 像素格式协商成了别的 | `--keep-raw`，然后 `ffmpeg -f rawvideo -pix_fmt yuyv422 -s 1920x1080 -i 裸帧 out.jpg` 单独复现 |
| 很慢（> 12 s） | 抓帧数多，或相机在低帧率档 | 降 `--count`；确认 `--list` 里的帧率 |
| `只能 640x480 才不报错` | 该相机高分辨率档不支持 YUYV | 换方法①（MJPG） |

---

## 五、AE 收敛（维护必读）

```
帧 1: 236.5   帧 8: 232.5   帧12: 213.4   帧16: 185.2   帧20: 156.6   帧24: 133.0
```

开流后自动曝光要 20 帧以上才收敛。脚本默认抓 24 帧、逐帧测 `YAVG`、挑最接近 140 的一帧。
**这套逻辑对 YUYV 和 MJPG 完全一样**，区别只是测量与切帧的手段（YUYV 用 `dd` 定长切，MJPG 用 SOI 定位）。

若要彻底去掉选帧开销：用 `v4l-utils` 锁死曝光（需装包，待确认），或用方法③的常开流让相机一直开着。

---

## 六、巡检清单

| 频率 | 检查 |
|---|---|
| 每次用前 | `ls -l /dev/video*`；`df -h /dev/shm`（至少 120 MB 空闲） |
| 每天 | `du -sh photo`；`ls /dev/shm/uvc_*` 清残留 |
| 换相机后 | `ffmpeg -f v4l2 -list_formats all -i /dev/video0` 看 `Raw` 那行的最高档；16MP 相机的 YUYV 会很低或没有，此时改用方法① |
| 换机器后 | `./build.sh` 重编 + 抓一张目检（A4 纸对着镜头看有没有偏色） |

---

## 七、禁止事项

| 禁令 | 原因 |
|---|---|
| 不在 ≥4MP 相机上硬套 YUYV 1080p 以上档位 | 带宽物理不可行，只会拿到半帧 |
| 不改 `src_orig/capture.c` | 它是官方原文基准 |
| 不用 `--no-auto-exposure` 做交付采集 | 会拿到未收敛帧 |
| 不把 `--count` 调到 20 以下 | 低于 AE 收敛帧数，选帧失效 |
| 不在 `/dev/shm` 很小（<100 MB）的机器上默认跑 | 会写不进临时帧 |
