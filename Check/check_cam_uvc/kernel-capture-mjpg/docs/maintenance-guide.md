# 方法①维护手册 — 内核官方 capture.c + MJPG 零转码

---

## 一、编译

```bash
cd /home/ztl/program/Check/check_cam_uvc/kernel-capture-mjpg
./build.sh            # gcc -O2 -Wall -o build/capture src/capture.c
./build.sh clean      # 删掉 build/ 重来
```

依赖只有 gcc 和 Linux 头文件，**不需要 cmake、不需要 ffmpeg 的头文件、不联网**。
板端 gcc 9.4.0 实测 0 warning。

**搬移后是否需要重新编译**：不需要。二进制里没有写死的路径，脚本按自身位置找 `build/capture`。
换了 CPU 架构（x86 → aarch64）才需要重编。

---

## 二、目录里每个文件是干什么的

| 文件 | 作用 | 改了会怎样 |
|---|---|---|
| `build.sh` | 编译入口 | — |
| `grab_frame.sh` / `grab_stream.sh` | 取图入口：起流 → 锁焦 → 取帧 → 落盘 | 平时只加参数，不改脚本 |
| `focus_set.sh` | 设/扫/存焦距（写 `focus_profiles.conf`） | 只加参数 |
| `uvc_keep.py` | 常开流的"最新帧"保持器（按 `FFD8/FFD9` 切帧） | 改它等于改取帧逻辑，谨慎 |
| `bench.sh` | 参数记录与基准（写 `photo/bench.csv`） | 只加参数 |
| `src/capture.c` | 内核官方示例 + 本方法补丁（MJPG、1920×1080、`-s` 传参、select 超时 8 s） | 改它就得重新 `./build.sh` |
| `src_orig/capture.c` | 内核 v5.10 原文，一字未改 | **只读**，用来 `diff` 出改了什么 |
| `patches/0002-*.patch` | 常量补丁：像素格式改 MJPG、分辨率 1920×1080、超时 2 s→8 s | 只作文档，不参与编译 |
| `patches/0004-*.patch` | 新增 `-s WxH` 运行期传参 | 同上 |
| `build/capture` | 编译产物 | 可随时删，`./build.sh` 恢复 |

核对当前源码与补丁是否一致：

```bash
diff -u src_orig/capture.c src/capture.c | head -40
```

---

## 三、输出位置与磁盘

默认落在 `<方法目录>/photo/<YYYYMMDD_HH>/`，单张约 135 KB（2MP）。

```bash
du -sh photo/*       # 本方法每个小时分区多大
find photo/mjpg -name '*.jpg' | wc -l
```

清理（只删两小时以前的，按需改 `-mmin`）：

```bash
find photo/mjpg -type f -name '*.jpg' -mmin +120 -delete
```

中间文件在 `/dev/shm`（内存盘），正常结束会自己删；异常中断可能残留：

```bash
ls -l /dev/shm/uvcM_*        # 残留就删
rm -f /dev/shm/uvcM_*
```

> 内存盘 `/dev/shm` 在板端通常只有几十 MB。如果出现"写临时文件失败"，把 `UVC_TMPDIR` 指到磁盘：
> `UVC_TMPDIR=/tmp ./grab_frame.sh`（会慢一点，但不会占满内存）。

---

## 四、排障表

| 现象 | 原因 | 处理 |
|---|---|---|
| `找不到抓拍程序：.../build/capture` | 没编译，或目录被搬走时漏了 `build/` | `./build.sh` |
| `无法自动探测分辨率：ffmpeg 没能枚举出 mjpeg 档位` | 相机不支持 MJPG，或节点选错 | `ffmpeg -f v4l2 -list_formats all -i /dev/video0` 看真实档位；或显式 `--width/--height` |
| `capture 抓拍失败` | 相机没插 / 被别的进程占着 / 权限 | `ls -l /dev/video*`；`sudo fuser -v /dev/video0`；把占用进程停掉 |
| 打不开 `/dev/video0`，但设备存在 | 该节点是元数据节点 | `ffmpeg -f v4l2 -list_formats all -i /dev/video0` 与 `/dev/video1` 各跑一次，能列出格式的才是采集节点 |
| `流内无 SOI(FF D8)，无有效帧` | 设备不支持 MJPG，或分辨率协商失败 | `--list` 确认有 MJPG；`--width/--height` 用列出的档位 |
| `帧过小（xxx 字节 < 阈值）` | 带宽不足丢包，或手给了过大的 `--min-size` | `--min-size auto`（默认）会按 `W×H/400` 自动放大；仍失败就降档 |
| 图片整幅发白 | AE 没收敛 **（不是环境光）** | 别用 `--no-auto-exposure`；`--count` 至少 20；`--target-luma` 调低 |
| 图片糊 | 定焦相机没对好焦；自动对焦相机首帧在寻焦 | 物理调焦，或 `--count` 加大（默认已涵盖） |
| 拍到的是上一帧画面 | UVC 流式特性 | `--count` 已远超 3 帧，正常不会出现；出现就是流卡住了，重插相机 |
| 花屏 / 半帧 | USB 带宽或线缆 | `--keep-raw` 留原始流复核；换直插口、降档 |

---

## 五、AE 收敛这件事（维护必读）

相机开流后自动曝光**从过长曝光开始往回收敛**，实测逐帧亮度：

```
帧 1: 236.5   帧 8: 232.5   帧12: 213.4   帧16: 185.2   帧20: 156.6   帧24: 133.0
```

- 收敛大约要 **20 帧以上**。
- 所以"抓 2 帧取最后一帧"必然拿到全白图 —— 2026-11-29 之前的版本就是这么错的。
- 现行脚本抓 `--count` 帧后逐帧测 `YAVG`，挑最接近 `--target-luma` 的那一帧，所以默认慢（6.6 s）但稳。
- 想快：相机长期开着（用 `ffmpeg-cli/stream.sh` 常开流），AE 早就稳了，此时 `--no-auto-exposure --count 2` 约 1 s。

**如果现场光源固定**，更彻底的做法是锁死曝光（`v4l-utils` 的 `auto_exposure=1` + 固定 `exposure_time_absolute`），
这样连选帧都省了。**要不要装 `v4l-utils` 需要你确认**（apt 装包，几 MB），目前方案不依赖它。

---

## 六、巡检清单

| 频率 | 检查 |
|---|---|
| 每次用前 | `ls -l /dev/video*`；`dmesg \| tail -5` 有没有新的 USB 错误 |
| 每天 | `du -sh photo/*`（按方法看）；`ls /dev/shm/uvcM_*` 有没有残留 |
| 换相机后 | `ffmpeg -f v4l2 -list_formats all -i /dev/video0` 记录真实档位；先直接 `./grab_frame.sh` 跑一遍（分辨率自动、焦距自动套存档），只把实测值回填手册；有自动对焦的相机用 `v4l2-ctl --list-ctrls` 看状态（需 `v4l-utils`，未装不影响出图） |
| 换机器后 | 直接 `./build.sh`（aarch64 要重编）+ 抓一张目检 |

---

## 七、禁止事项

| 禁令 | 原因 |
|---|---|
| 不修改 `src_orig/capture.c` | 它是"官方原文"基准，改了就没法 diff |
| 不在 `<方法目录>/photo/` 下手工放非图片文件 | 清理脚本按目录整删，会一起删掉 |
| 不用 `--no-auto-exposure` 做交付采集 | 会拿到未收敛帧，交付图不可用 |
| 不把 `--count` 调到 20 以下 | 低于 AE 收敛帧数，选帧失去意义 |
