# 方法①来源与补丁 — 每一行代码的出处

目标：一眼看出**哪些是官方原文、哪些是我们改的、为什么改**。

---

## 一、部件来源

| 部件 | 出处 | 许可 / 说明 |
|---|---|---|
| `src_orig/capture.c` | Linux 内核示例 `Documentation/userspace-api/media/v4l/capture.c.rst` @ **v5.10**（与本板内核 5.10.226 同代） | 文件头写明 *"This program can be used and distributed without restrictions."* |
| `src/capture.c` | 上面那份 + 补丁 0002 + 0004（见第二节） | 同上 |
| `grep` / `head` / `tail` / `cut` / `wc` / `dd` / `sed` / `awk` | GNU coreutils / mawk，系统自带 | 只做字节定位与切分，不含算法 |
| `ffmpeg` | 板端系统包 **4.2.7**（Ubuntu 20.04 源） | 只用于 `-vf signalstats` **测量亮度**，不参与输出编码 |
| `od` / `printf` | coreutils / shell 内建 | 校验帧首 `FFD8` |

**核对该文件是否被改过**：

```bash
cmp src_orig/capture.c src/capture.c   # 有差异属正常（就是下面 4 处改动）
diff -u src_orig/capture.c src/capture.c
```

---

## 二、本方法的全部改动（4 处，一行不多）

### 补丁 0002：常量改为 MJPG / 1920×1080 / 超时 8 s

```diff
-			tv.tv_sec = 2;
+			tv.tv_sec = 8;
...
-		fmt.fmt.pix.width       = 640;
-		fmt.fmt.pix.height      = 480;
+		fmt.fmt.pix.width       = 1920;
+		fmt.fmt.pix.height      = 1080;
-		fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
+		fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_MJPEG;
```

- **为什么超时要 8 s**：本相机 YUYV 1080p 首帧初始化要 2.4 s，官方默认 2 s 会直接 `select` 超时退出。
- **为什么默认 1920×1080**：本相机最大档。别的相机用 `-s` 覆盖，不用改这里。

### 补丁 0004：新增 `-s WxH`（本项目唯一一处"非常量"改动）

```diff
+static int              req_width  = 1920;
+static int              req_height = 1080;
...
+		case 's': { /* "WxH" → req_width/req_height */ }
...
-		fmt.fmt.pix.width       = 1920;
-		fmt.fmt.pix.height      = 1080;
+		fmt.fmt.pix.width       = req_width;
+		fmt.fmt.pix.height      = req_height;
```

- **为什么要有它**：16MP 相机到手后不用改源码重编译，`-s 4608x3456` 就行。
- 改动范围：2 个全局变量 + 1 个 getopt 分支 + 2 行 S_FMT 赋值。**主流程（开流/取帧/关流）一行未动。**

### 与官方原文的差异汇总

| 位置 | 官方 | 本方法 |
|---|---|---|
| `select` 超时 | 2 s | 8 s |
| 默认分辨率 | 640×480 | 1920×1080（可用 `-s` 覆盖） |
| 像素格式 | `V4L2_PIX_FMT_YUYV` | `V4L2_PIX_FMT_MJPEG` |
| 分辨率来源 | 编译期常量 | 运行期 `-s` 参数 |
| 帮助文字 | `%dx%d YUYV` | `%dx%d MJPG` |

除此之外**没有加任何功能**：没有对焦、没有曝光控制、没有解码、没有重编码。

---

## 三、脚本里"看起来像算法"的部分，其实是什么

### 3.1 切帧：为什么不用解码

UVC 的 MJPG 是相机端编码好的 **完整 JPEG 字节流**，一帧就是 `FF D8 ... FF D9`。
多个缓冲区顺序写进同一个文件后，只需要找出所有 `FF D8` 的位置，第 K 个到第 K+1 个之间就是一帧：

```bash
grep -abo "$SOI" "$ALL" | cut -d: -f1     # 所有 SOI 偏移
dd if="$ALL" of="$CUR" bs=1 skip=$START count=$LEN
```

为什么可以放心按 `FF D9` 截尾：MJPG 的熵编码段对 `0xFF` 做了字节 stuffing（`FF` → `FF 00`），
所以除了真实的 EOI 标记，码流里不会出现 `FF D9`。这一条是核心依据，写错了会切出半帧。

### 3.2 选帧：只是一次比较

```bash
ffmpeg -f mjpeg -i stream -vf "scale=320:180,signalstats,metadata=print:key=...YAVG..." -f null -
# → 得到每帧的平均亮度
awk '…|YAVG-140| 最小…'                    # → 得到第几帧
```

`scale=320:180` 只是为了快（测亮度和全尺寸测几乎一样），**输出用的仍是原始全尺寸帧**。

### 3.3 这里没有自写图像处理

没有解码、没有缩放、没有重编码、没有调色。脚本只做三件事：调官方工具、比较数字、按字节切割。

---

## 四、数据流（每个箭头都是官方工具）

```
/dev/video0 ──(capture.c: mmap 收帧)──▶ /dev/shm/xxx.all   (N 帧 MJPG 拼接流)
                                              │
                        ffmpeg signalstats ───┴──▶ 每帧 YAVG（只测量）
                                              │
                              awk 选最接近 140 的第 K 帧
                                              │
                        grep -abo FF D8 ──────┴──▶ 第 K 帧偏移
                                              │
                        dd / tail ────────────┴──▶ 一帧完整 JPEG（原始字节）
                                              │
                        head 截到首个 FF D9 ──┴──▶ 校验 FFD8 + 体积 → 落盘
```

---

## 五、诚实声明：与"零自写"的边界

- `capture.c` 是**官方示例改造**，不是我们原创；改造内容就是第二节那 4 处。
- 脚本是**编排**（bash 调用官方工具），不是图像算法。
- 唯一的判断逻辑是"哪个亮度更接近 140"和"第 K 个 SOI 在哪"，都是数值比较/字节查找。
- 已知没做的事：曝光锁定、白平衡锁定、自动对焦控制、色彩校正 —— 全部交给相机固件。

---

## 六、变更记录

| 日期 | 变更 |
|---|---|
| 2026-11-29 | 首次落地：官方原文 + 常量补丁（YUYV 1920×1080） |
| 2026-11-29 | MJPG 变体（补丁 0002）与 `-s` 传参（0003/0004） |
| 2026-11-30 | 脚本改为"抓 N 帧 + signalstats 选帧"，修复过曝 |
| 2026-12-01 | 目录重构：本方法独立成 `kernel-capture-mjpg/`，补丁按方法拆分，路径全部改为相对推导 |
