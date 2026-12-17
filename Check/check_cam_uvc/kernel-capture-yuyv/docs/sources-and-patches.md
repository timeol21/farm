# 方法②来源与补丁 — 每一行代码的出处

---

## 一、部件来源

| 部件 | 出处 | 说明 |
|---|---|---|
| `src_orig/capture.c` | Linux 内核示例 `Documentation/userspace-api/media/v4l/capture.c.rst` @ **v5.10** | 文件头："This program can be used and distributed without restrictions." |
| `src/capture.c` | 上文 + 补丁 0001 + 0003 | 改动见第二节 |
| `dd` | GNU coreutils | 按固定帧长 `W*H*2` 切第 K 帧 |
| `ffmpeg` | 板端系统包 4.2.7 | `signalstats` 测亮度；`-q:v` 编码 JPEG |
| `awk` / `sed` / `grep` | 系统自带 | 数值比较与文本处理 |

与 `kernel-capture-mjpg/` 的差别仅三处：像素格式（`YUYV` vs `MJPEG`）、
帮助文字、以及"怎么切帧"（此处按固定帧长 `dd`，那边按 `FF D8` 定位）。

---

## 二、本方法的全部改动

### 补丁 0001：常量改为 1920×1080 + 超时 8 s

```diff
-			tv.tv_sec = 2;
+			tv.tv_sec = 8;
...
-		fmt.fmt.pix.width       = 640;
-		fmt.fmt.pix.height      = 480;
+		fmt.fmt.pix.width       = 1920;
+		fmt.fmt.pix.height      = 1080;
```

像素格式保持官方原始的 `V4L2_PIX_FMT_YUYV` 不动。

### 补丁 0003：新增 `-s WxH` 运行期传参

```diff
+static int              req_width  = 1920;
+static int              req_height = 1080;
...
+/* getopt: 's' → 解析 "WxH" */
...
-		fmt.fmt.pix.width       = 1920;
-		fmt.fmt.pix.height      = 1080;
+		fmt.fmt.pix.width       = req_width;
+		fmt.fmt.pix.height      = req_height;
```

| 位置 | 官方 | 本方法 |
|---|---|---|
| `select` 超时 | 2 s | 8 s |
| 默认分辨率 | 640×480 | 1920×1080（`-s` 可覆盖） |
| 分辨率来源 | 编译期常量 | 运行期参数 |

**没有**加解码、编码、对焦、曝光控制。编码全部交给外部 `ffmpeg`。

---

## 三、脚本里做了什么（都不是算法）

### 3.1 YUYV 帧长为什么是 `W*H*2`

V4L2 的 YUYV（`V4L2_PIX_FMT_YUYV`）= 每个像素占 **2 字节**、色度 4:2:2 采样。
1920×1080 即 `1920*1080*2 = 4,147,200` 字节/帧，无压缩、无对齐填充。
所以第 K 帧就是文件偏移 `(K-1)*帧长` 起的固定长度字节 —— 一条 `dd` 就能切出来。

### 3.2 编码这一条命令

```bash
ffmpeg -f rawvideo -pix_fmt yuyv422 -s 1920x1080 -i 裸帧 -q:v 2 out.jpg
```

- `-q:v 2`：JPEG 质量刻度 2（1~31，越小越好）。实测 q=1 会被编码器钳位，收益为零；
- 输出为 `yuvj422p`（4:2:2），与源数据一致，没有隐藏的色度降采样；
- PNG 无损同帧对比：2.24 MB / 编码 1100 ms，q=2 已接近视觉透明，收益可忽略，故不采用。

### 3.3 选帧只是一次数值比较

见 `../maintenance-guide.md` 第五节。测量用 ffmpeg 滤镜，挑选用 awk 求 `|YAVG-140|` 最小，不涉及像素处理。

---

## 四、与"零自写"的边界

- `capture.c` 的改动只有第二节那 4 处常量/参数。
- 脚本是编排：调官方工具、比数字、按字节切。
- 唯一自写的判断逻辑：`|YAVG - target|` 最小、帧长整除校验。
- 没做的事：曝光锁定、白平衡、对焦、色彩校正、任何形式的像素运算。

---

## 五、变更记录

| 日期 | 变更 |
|---|---|
| 2026-11-29 | 落地官方原文 + 补丁 0001（YUYV 1920×1080） |
| 2026-11-29 | 补丁 0003 增加 `-s` 传参，换相机不改源码 |
| 2026-11-30 | 脚本改为"抓 N 帧 + signalstats 选帧"，修复过曝；四组优化实验确认 q=2 已到清晰度上限 |
| 2026-12-01 | 目录重构：本方法独立成 `kernel-capture-yuyv/`；补丁按方法拆分；路径改相对推导 |
