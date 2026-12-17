# 方法对照与历史

本文件回答四个问题：三个方法是什么关系、`_history/` 里的 1129 是什么、这里以前有哪些重复的东西、
**为什么把自写的 `v4l2-tool` 删掉了**。

---

## 一、三个方法的关系

不是三个版本，是**三条不同的技术路线**，长期共存、各自独立：

```
                同一个目标：从 /dev/videoN 拿到一张能用的 JPEG
                              │
        ┌─────────────────────┼─────────────────────┐
        │                     │                     │
  ① kernel-capture-mjpg  ② kernel-capture-yuyv   ③ ffmpeg-cli
  内核官方 capture.c      内核官方 capture.c       系统 ffmpeg 进程
  取相机 MJPG 零转码       取 YUYV 后板上编码      取相机 MJPG 零转码
        │                     │                     │
   要 gcc 编译            要 gcc 编译           不用编译
```

**三者互不调用、互不依赖**。任意一个目录被删掉，另外两个照常能编译、能跑。

共同点（这是它们能共用一套输出与文档的原因）：

- 都只做"取一张静态图"，不做录像、不做算法、不写像素处理代码；
- 输出统一按方法分目录：`photo/uvc/{mjpg,yuyv,ffmpeg}/<YYYYMMDD_HH>/<时间戳>_<方法>.jpg`；
- 都只读相机，**不写任何 V4L2 控制项**（不对焦、不改曝光白平衡）。

真正的差异：

| 差异点 | ① | ② | ③ |
|---|---|---|---|
| 相机吐什么 | MJPG（已压缩） | YUYV（未压缩） | MJPG |
| 板上编码 | 无 | ffmpeg `-q:v 2` | 无（`-c:v copy`） |
| 挑帧方式 | 收一段流（24~60 帧，自动保证 ≥2.5 秒）按亮度挑 | 收 24 帧按亮度挑 | 不挑，按秒数取最后一帧 |
| 2MP 输出 | 229 KB | 490 KB | 168~202 KB |
| 16MP 可行性 | 可行 | **不可行**（32 MB/帧 > USB2 约 24 MB/s） | 可行 |

---

## 二、`_history/grab_uvc-20261129.sh` 是什么

**2026-11-29 那版 YUYV 抓拍脚本的原样快照，只作证据，不参与运行。**

那时脚本是"`capture -c 2` 抓 2 帧 → 取最后一帧 → ffmpeg 编码"，结果**经常整幅发白**（实测 YAVG 236~254）。

2026-11-30 收 24 帧逐帧测亮度，定位到真因：**自动曝光要 20+ 帧才收敛**

```
帧 1: 236.5   帧 8: 232.5   帧12: 213.4   帧16: 185.2   帧20: 156.6   帧24: 133.0
```

取第 2 帧 = 永远取到还没收敛的那张。现行脚本因此改成"收 N 帧 + 测亮度 + 挑最接近 140 的帧"。

**为什么还留着**：以后再有人报"照片怎么又白了"，拿这份旧脚本和现行脚本在同一台相机上各跑一次，
一眼能分清是"挑帧逻辑退化"还是"相机/光照变了"。

同期那个 `capture_uvc.old.1129/` 目录（56 K、11 个文件）里，除这一个脚本外
`README.md`、`PROVENANCE.md`、`src/`、`src_orig/`、`patches/`、编译好的 `capture`
**全部是当时正式目录的逐字节副本**，没有独立信息，已于 2026-12-01 重构时删除。

---

## 三、为什么删掉了自写的 `v4l2-tool`

**它是 AI 写的 800 行 C++（自己 `ioctl` + `mmap` 操作 V4L2），于 2026-12-01 删除。**

删它的理由，按重要性排序：

1. **没有官方出处。** 本项目的硬要求是"取图代码每一行都能溯源"——①② 是内核官方示例（可 diff），
   ③ 是发行版官方 ffmpeg 包。自写代码做不到这一点，留在树里就会有人误用它做交付。
2. **它做的事都有官方替代**，且替代品已在板端：

| 原来用它 | 现在用（官方） |
|---|---|
| `--list` 枚举格式/分辨率 | `ffmpeg -hide_banner -f v4l2 -list_formats all -i /dev/video0` |
| `--ctrl` 只读看控制项 | `v4l2-ctl --list-ctrls`（`v4l-utils` 包；板端未装，需要时 `sudo apt install v4l-utils`） |
| 不带参数抓一张 | `ffmpeg-cli/grab_once.sh`（`-c:v copy`，零转码） |

3. **它有一个隐藏的坑**：默认只丢 3 帧，拿到的其实是**自动曝光未收敛的帧**（实测 YAVG 234，画面像蒙了雾）。
   要正常亮度得手动 `--skip 45`。一个"看起来能出图、其实出的是坏图"的工具，比没有这个工具更危险。

代价（如实记录）：删掉之后，"这张图偏亮是因为 AE 没收敛"这句话不再由程序主动打印，
改为写在方法③使用手册的第一节里。这个代价小于维护一份无出处的 800 行 C++。

历史细节：它原名 `check_cam_uvc`（与目录同名，容易混淆），重构时先改名成 `v4l2-tool`，随后整体删除。
`docs/uvc-technical-design-and-handover.md` 第 8 章保留了它的设计记录，**标注为已作废**。

---

## 四、以前有哪些重复的东西（2026-12-01 清理记录）

| 重复项 | 当时的状况 | 处理 |
|---|---|---|
| `capture_uvc.old.1129/`（56 K，11 个文件） | 与正式目录 90% 相同，只有 `grab_uvc.sh` 有独立价值 | 只留旧脚本 → `_history/`，其余删除 |
| YUYV 与 MJPG 两套源码挤在同一个 `capture_uvc/` | 两个 `capture.c` 只差 3 行，却和两套脚本混在一起，看不出"这是两条路线" | 拆成 `kernel-capture-yuyv/` 与 `kernel-capture-mjpg/`，各自带脚本与文档 |
| `capture`、`capture_mjpg`、`capture_orig` 三个二进制躺在源码目录 | 与 `src/` 混放 | 统一进 `build/`；`capture_orig` 不再需要（`src_orig/` 源码在） |
| 根目录 `uvc-technical-design-and-handover.md` | 与各方法文档有内容重叠 | 归到 `docs/`；各方法只讲自己的事，交叉引用而不复制 |
| 自写 `v4l2-tool/`（800 行 C++ + CMake） | 无官方出处，且有默认值陷阱 | **整体删除**（理由见第三节） |

**故意保留的"重复"**（不要当冗余去清）：

- `kernel-capture-*/src_orig/capture.c` 各存一份内核原文。两份内容相同，但**每个方法目录必须能单独搬走并自证来源**。
  核对：`cmp kernel-capture-mjpg/src_orig/capture.c kernel-capture-yuyv/src_orig/capture.c` 无输出即一致。
- 三个脚本里各带一份 `photo_root()` / `probe_size()`（各约 12 行）。抽成公共文件就会让方法目录依赖外部文件，
  **违反"单独搬走也能跑"**，所以各自留一份。

---

## 四之二、16MP 相机上各方法的实测（2026-12-03）

相机：Sonix `0c45:636d`，UVC，最大档 **4656×3496（16.3 MP）**，**自动对焦**，接在 USB2 口。

| 方法 | 16MP 能不能取到 | 锐度 sobel | 耗时 | 备注 |
|---|---|---|---|---|
| ① 默认（按亮度挑，60 帧） | 能，但**是软片** | 19.96 | 30 s | 挑中第 6 帧：亮度刚好 140，对焦没完成 |
| ① `--pick sharp`（60 帧 / 尾段 20） | 能，勉强 | 22.8~24.9 | 18 s | 冷启动时对焦可能还没锁死 |
| ① `--pick sharp`（150 帧 / 尾段 30） | 能，**最好** | **27.4~28.2** | 40 s | 零转码，字节未改 |
| ② YUYV 4656×3496 | **不能** | — | 8.3 s 后 rc=2 | `select timeout`，相机该档不出帧 |
| ③ `grab_once.sh`（-t 3） | 能 | 27.2 | 6.7 s | 取 3 秒末帧 |
| ③ 常开流（预热 ≥4 s） | 能，**最快** | 27.8 | 0.04~1 s | 预热不足会掉到 18.9~20.8 |
| 参考：2MP 定焦相机 1080p | — | 27.3 | 7 s | 说明 16MP 锁焦后清晰度同级 |

**画质归因（量化表实测，2026-12-03）**：同一台 16MP 相机在不同档位下，固件给的 JPEG 质量不同——

| 档位 | 体积 | 比特/像素 | JPEG 质量（DQT 推算） | 平均量化步长 |
|---|---|---|---|---|
| 4656×3496（16MP） | 1.09 MB | 0.56 | **≈ 64** | 41.2 |
| 3264×2448（8MP） | 753 KB | 0.79 | ≈ 82 | 20.3 |
| 2592×1944（5MP） | 517 KB | 0.86 | ≈ 82 | 20.3 |

即**切到 16MP 时相机把量化表粗了一倍**，每像素码率少 35%——这就是"16MP 不如 5MP 清楚"的直接原因，
与脚本无关（脚本一个字节都没改相机输出）。补充证据：
往返实验（16MP→8MP→16MP）锐度只掉 8.7%，说明画面里真正高于 8MP 的细节很少，多出来的像素多为空放大；
`lsusb -t` 显示相机是 USB2 设备（480 Mbps），插到板子的 USB3 口也不会变快。

**两条结论**：

1. **清晰度取决于"等没等自动对焦收敛"，不取决于选哪条管道。** 锁焦后三条管道都在 27~28；
   没锁焦时全部掉到 19~21（低约 30%）。
2. **判据要按相机类型选**：定焦（2MP）用亮度挑帧就够；自动对焦（16MP）必须按锐度挑帧，
   否则会挑到"曝光正好、对焦没完成"的帧。这就是 `grab_2MP.sh` 与 `grab_16MP.sh` 的唯一实质差别。

## 五、时间线

| 日期 | 事件 |
|---|---|
| 2026-11-29 | 首次跑通 UVC 抓拍（官方 `capture.c` + ffmpeg）；脚本抓 2 帧取末帧；同日写了诊断工具 `check_cam_uvc` |
| 2026-11-30 | **过曝根因定位**：不是环境光，是 AE 未收敛 → 两脚本改为"收 N 帧选帧"；新增 `-s WxH` 与最大档自动探测 |
| 2026-11-30 晚 | 验证常开流：冷启 1.5 s 首帧、3 s 曝光稳定、29.2 fps、拍照 4.4 ms（落 eMMC）→ 方法③ `stream.sh` 的来源 |
| 2026-12-01 | **第一次重构**：`check_cam` → `check_cam_uvc`，按取图方法拆成四个自包含目录 |
| 2026-12-01 晚 | **第二次重构**：删除自写 `v4l2-tool`；档位枚举改用 `ffmpeg -list_formats`；`grab_once.sh` 从"重编码"改为"`-c:v copy` 零转码 + `-t 3` 等 AE"；每个方法文档改为完全独立 |

---

## 六、旧路径 → 新路径对照（看旧文档/旧记忆时用）

| 旧 | 新 |
|---|---|
| `check_cam/` | `check_cam_uvc/` |
| `capture_uvc/grab_uvc.sh` | `kernel-capture-yuyv/grab.sh` |
| `capture_uvc/grab_mjpg.sh` | `kernel-capture-mjpg/grab.sh` |
| `capture_uvc/src/`、`src_mjpg/` | `kernel-capture-yuyv/src/`、`kernel-capture-mjpg/src/` |
| `capture_uvc/patches/0001,0003` | `kernel-capture-yuyv/patches/` |
| `capture_uvc/patches/0002,0004` | `kernel-capture-mjpg/patches/` |
| `capture_uvc/PROVENANCE.md` | `kernel-capture-*/docs/sources-and-patches.md` |
| `capture_uvc/README.md` | `kernel-capture-*/docs/user-guide.md` |
| `capture_uvc/samples/` | `check_cam_uvc/samples/` |
| `check_cam_uvc/`（诊断工具，后改名 `v4l2-tool/`） | **已删除**；枚举用 `ffmpeg -list_formats`，抓图用 `ffmpeg-cli/grab_once.sh` |
| `capture_uvc.old.1129/grab_uvc.sh` | `_history/grab_uvc-20261129.sh` |
| `check_cam/photo/uvc/` | `check_cam_uvc/photo/uvc/<方法>/`（按方法再分一层） |

> 两个 capture 方法的二进制都叫 `build/capture`（不同目录，互不冲突），与内核示例同名，避免"文件名暗示功能"。
