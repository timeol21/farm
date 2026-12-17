# 方法③ ffmpeg-cli —— 脚本参数手册

> 位置：本文件与所有 `.sh` 同级。
> 方法本质：**不编译任何东西**，直接用板端已装的 ffmpeg（Ubuntu 20.04 官方包 4.2.7）
> 读 `/dev/video0` 的 MJPG 流，`-c:v copy` 原样搬运相机 JPEG 字节，零转码。

**两个代价必须先知道**：
1. 16MP 档 ffmpeg 常驻内存约 **2 GB**（960p 约 1 GB），方法①只有 ~78 MB；
2. 单张一次性调用要 5~9 秒，但**起流之后**每张只要 0.3~0.8 秒。

---

## 一、调试总则（五条铁律）

1. **`/dev/video0` 只能被一个程序占用**；先 `./grab_stream.sh status`。
2. **先 `status` 再动手**（`grab_stream.sh status`、`focus_set.sh status`）。
3. **sobel 只在同分辨率之间可比**。
4. **锁焦必须在有流时做**；关流后马达归位。
5. **ffmpeg 的日志在 `/dev/shm/uvc_stream.log`**，起流失败先看这个文件。

---

## 二、脚本清单

| 脚本 | 一句话 | 占相机 | 关流 |
|---|---|---|---|
| `stream.sh` | 底层常开流工具（start/photo/stop/status） | 是（持续） | 手动 stop |
| `grab_stream.sh` | 常开流 + **自动锁焦**（推荐） | 是（持续） | 手动 stop |
| `grab_frame.sh` | **单帧**取图（起→锁焦→拍→关） | 是 | 自己关 |
| `focus_set.sh` | **手动设/扫/存焦距** | 扫描时占 | 自己关 |
| `bench.sh` | 参数记录 + 性能基准 | 是 | 自己关 |

---

## 三、`stream.sh`（底层常开流工具）

```
./stream.sh start [--dev 设备] [--width auto|N] [--height auto|N] [--wait 3]
./stream.sh photo [--out 路径]
./stream.sh status
./stream.sh stop
```

| 参数 | 默认 | 作用 |
|---|---|---|
| `--width` / `--height` | `auto` | 分辨率；`auto` = 枚举 MJPG 最大档 |
| `--wait` | `3` | 起流后等几秒让 AE 收敛 |
| `--out`（photo） | 空 | 指定输出；默认 `photo/<YYYYMMDD_HH>/<时间戳>_ffmpeg-stream.jpg` |

**运行态**：`/dev/shm/uvc_stream.jpg`（最新帧）、`uvc_stream.pid`、`uvc_stream.log`。
拍照时脚本会校验文件尾部 16 字节内是否有 `FFD9`（`-update 1` 有半帧覆盖窗口），没有就 20 ms 重试。

**返回码**：`0` / `1` / `2` / `3`（没在运行）/ `4`（探测失败）。

> `stream.sh` 本身**不锁焦**。要锁焦用 `grab_stream.sh`，或手工 `./focus_set.sh apply`。

---

## 四、`grab_stream.sh`（常开流 + 自动锁焦，推荐）

```
./grab_stream.sh start [--size 4656x3496] [--focus N|auto] [--warm 6]
./grab_stream.sh photo [--out 路径] [--min-sharp N]
./grab_stream.sh status
./grab_stream.sh stop
```

| 参数 | 默认 | 作用 |
|---|---|---|
| `--size` | `4656x3496` | 起流分辨率（换算成 `stream.sh --width/--height`） |
| `--focus N` | 空 | 本次流临时锁到 N；`auto` 保持自动对焦 |
| `--warm` | `6` | 锁焦前 AF 预热秒数（<4 秒实测锁不上） |
| `--out`（photo） | 空 | 指定输出；默认 `photo/<YYYYMMDD_HH>/<时间戳>_ffmpeg-stream.jpg` |
| `--min-sharp`（photo） | `0` | 中心区 sobel 下限，低于它返回 `5`；`0` = 不判定，只报数。量纲同 `center sobel` / `scan` 表 / `ref-sobel`；图已落盘，不删 |

内部：`stream.sh start`（不额外等 AE）→ `focus_set.sh apply --warm N` → 等一帧新帧 → `photo` 才可靠。

---

## 五、`grab_frame.sh`（单帧）

```
./grab_frame.sh [--size 4656x3496] [--focus N|auto] [--warm 6]
                [--out 路径] [--min-sharp N] [--keep-stream]
```

参数语义同上。流程：起流 → 锁焦 → 取一张 → 关流；流已在跑时只拍不关。

**返回码**：`0` / `2` / `3` / `5`。

---

## 六、`focus_set.sh`（手动设焦距）

```
./focus_set.sh status | set N | auto | scan [lo] [hi] [step] [settle_s] | save [备注] | apply [--warm N] | show
```

| 子命令 | 参数 | 作用 |
|---|---|---|
| `status` | — | 相机身份、当前焦点、本机存档、是否被占 |
| `set N` | 1–1023 | 写马达位置并读回 |
| `auto` | — | 交回自动对焦 |
| `scan lo hi step [settle]` | 区间、步长、每档等待秒数 | **有流时流内逐档扫**（16MP 推荐）；采集串行、算锐度三核并行；无流时降级 720p 5 帧短流，仅粗定位 |
| `save [备注]` | 备注可选 | 按相机身份写入 `focus_profiles.conf` |
| `apply [--warm N]` | 默认 6 | 按存档锁焦 |
| `show` | — | 打印存档表 |

`grab_stream.sh` / `grab_frame.sh` 内部都会调用 `apply`，所以**你只需要 `scan` + `set` + `save` 一次**。

**环境变量**：`DEV`（默认 `/dev/video0`）、`FOCUS_PROF`（默认本目录 `focus_profiles.conf`）、`UVC_TMPDIR`（默认 `/dev/shm`）、`SCAN_WORKERS`（`scan` 算锐度的并行进程数，默认 3，即 4 核留 1 核）。

**输出格式**：采集进度只占一行（终端里用 `\r` 覆写，不刷屏）；完成后按 `focus_absolute` 升序打印 `值  锐度` 表，就是 `focus_out/scan_manual.txt` 的内容。表格走 stdout、进度走 stderr，`./focus_set.sh scan ... 2>/dev/null` 可只取纯表。

**`scan` 为什么只有约 1.2 倍加速**：马达是单设备、一次只能停在一个位置，各档采集必须串行（每档 `settle` + 出帧约 1.7 s，10 档约 17 s），只有「解码 + sobel」这一段（16MP 约 0.8 s/帧）能并行。实测 380–470 十档：串行 20.5 s、三核 16.7 s，**1.23 倍**，已接近「采集不可并行」的理论上限。同一批 jpg 在 1 / 3 / 4 路下算出的 sobel 逐位相同，说明并行不改变数值。想再快只能压 `settle`，代价是马达未完全到位、读数偏低 3~6%。

---

## 七、`bench.sh`

```
./bench.sh [--sizes "1920x1080 4656x3496"] [--repeat 3] [--warm 5]
```

输出 `photo/bench.csv`、`photo/bench_ffmpeg.md`、`photo/bench/`。
字段：`ts,method,size,elapsed_s,bytes,bpp,sobel,cpu_pct,rss_kb,file`。

**本方法必看 `rss_kb`**：16MP 常开流约 2 GB，若板子还要跑别的服务，这就是硬约束。

---

## 八、返回码汇总

| 码 | 含义 | 常见原因 |
|---|---|---|
| 0 | 成功 | — |
| 1 | 参数错误 | — |
| 2 | 起流/取帧失败 | 设备被占、ffmpeg 报错（看 `/dev/shm/uvc_stream.log`） |
| 3 | 没在运行 / 设备被占 | 没 `start` 就 `photo` |
| 4 | 分辨率探测失败 | ffmpeg 枚举不出 MJPG 档 |
| 5 | 锐度未达标 | 没锁上焦 / 距离变了 |
| 7 | 帧不完整 | 尾部无 `FFD9`，多为设备异常 |

---

## 九、调试配方

**A. 不要编译，只要一张 16MP**

```sh
./grab_frame.sh --size 4656x3496    # 起流→锁焦→取一张→关流，约 8~9 s
./grab_frame.sh --size 1920x1080    # 只是要一张 1080p 的话
```

**B. 要连拍 20 张**

```sh
./grab_stream.sh start --size 4656x3496        # 约 8~9 s（含锁焦）
for i in $(seq 20); do ./grab_stream.sh photo; done
./grab_stream.sh stop
```

**C. 调焦**

```sh
./focus_set.sh scan 300 700 25
./focus_set.sh set 425
./grab_frame.sh --size 1920x1080
./focus_set.sh save 我的机位
```

**D. 确认内存能否承受常驻**

```sh
./grab_stream.sh start --size 4656x3496
grep VmRSS /proc/$(cat /dev/shm/uvc_stream.pid)/status
./grab_stream.sh stop
```

---

## 十、故障速查

| 现象 | 原因 | 处理 |
|---|---|---|
| 起流失败，log 为空 | 相机被占 | `./grab_stream.sh stop` 或 `../kernel-capture-mjpg/grab_stream.sh stop` |
| `流已在跑，但 photo 拿到很糊` | 拿到锁焦前的旧帧 | 用 `grab_stream.sh`（它等新帧）；别用裸 `stream.sh` 后立刻拍 |
| 内存暴涨 / 被 OOM 杀掉 | 16MP 常开流约 2 GB | 降到 8MP，或改用方法① 常开流（78 MB） |
| 单张要 5~9 秒 | 一次性调用每次都要重新起流 | 改用 `grab_stream.sh` 常开流 |
| `-t` 改成 1 秒后图偏白 | AE 没收敛 | 保持 `--seconds 3`，或改 `--pick` 思路用新脚本 |
