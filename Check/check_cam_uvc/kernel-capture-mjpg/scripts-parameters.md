# 方法① kernel-capture-mjpg —— 脚本参数手册

> 位置：本文件与所有 `.sh` 同级。改任何脚本前先读「调试总则」，能避免 80% 的误判。
> 方法本质：内核官方 `capture` 采 MJPG → 按 SOI/EOI 切帧 → **零转码**直出相机原始 JPEG。

---

## 一、调试总则（五条铁律）

1. **`/dev/video0` 同时只能被一个程序占用**。跑任何采集脚本前，先确认没有常开流在跑：
   `./grab_stream.sh status`，或直接 `ls -l /proc/*/fd/* 2>/dev/null | grep video0`。
2. **先 `status` 再动手**。`focus_set.sh status` 会告诉你：相机身份、当前焦点、本机存档、设备是否被占。
3. **锐度（sobel）只在同分辨率之间可比**。16MP 的 23 和 1080p 的 43 不是"画质变差"，是量纲不同。
4. **锁定对焦必须在有流的时候做**。流一停，马达归位；"设值→起流→拍一张→关流"实测 4 次只有 1 次成功。
5. **报错先看返回码**，每个脚本的返回码含义在文末汇总表。非 0 时脚本已经把原因打到 stderr。

---

## 二、脚本清单

| 脚本 | 一句话 | 占相机 | 关流 |
|---|---|---|---|
| `build.sh` | 编译 `build/capture` | 否 | — |
| `focus_set.sh` | **手动设/扫/存焦距**（推荐入口） | 扫描时占 | 自己关 |
| `grab_stream.sh` | **常开流**取帧（连拍） | 是（持续） | 手动 stop |
| `grab_frame.sh` | **单帧**取图（起→锁焦→拍→关） | 是 | 自己关 |
| `bench.sh` | 参数记录 + 性能基准 | 是 | 自己关 |

---

## 三、`build.sh`

| 用法 | 作用 |
|---|---|
| `./build.sh` | `gcc -O2 -Wall -o build/capture src/capture.c` |
| `./build.sh clean` | 删除 `build/` |

无其它参数。源码在 `src/`，原始版本在 `src_orig/`，改动以 patch 形式记录在 `patches/`。

---

## 四、`focus_set.sh`（手动设焦距，推荐入口）

```
./focus_set.sh status
./focus_set.sh set N
./focus_set.sh auto
./focus_set.sh scan [lo] [hi] [step] [settle_s]
./focus_set.sh save [备注]
./focus_set.sh apply [--warm N]
./focus_set.sh show
```

| 子命令 | 参数 | 作用 | 注意 |
|---|---|---|---|
| `status` | — | 设备 / 相机身份 / 当前 `focus_auto`+`focus_absolute` / 本机存档 / 是否被占用 | 任何操作前先跑这个 |
| `set N` | `N` = 1–1023 | 写马达位置，读回复核 | 没有流时只对"当场"有效，另起流会归位 |
| `auto` | — | 交回相机自动对焦（收敛 4~7 s） | — |
| `scan lo hi step [settle]` | 默认 `300 700 16 1` | **有流时：流内逐档扫**，不重起流、AE 已收敛（16MP 的唯一正确做法）；**无流时：降级 720p 5 帧短流**，仅用于粗定位 | 每档等 `settle` 秒（默认 1）；16MP 每档约 1.8 s。采集串行、算锐度三核并行 |
| `save [备注]` | 备注可选 | 把"当前值"按相机身份写进 `focus_profiles.conf` | 当前若是 `focus_auto=1` 会拒绝保存 |
| `apply [--warm N]` | `--warm` 默认 6 | 按存档值锁焦；有流时先让 AF 跑 N 秒再锁 | `grab_stream.sh` / `grab_frame.sh` 内部自动调用 |
| `show` | — | 打印存档表与本机身份 | — |

**环境变量**：`DEV`（默认 `/dev/video0`）、`FOCUS_PROF`（默认本目录 `focus_profiles.conf`）、`UVC_TMPDIR`（默认 `/dev/shm`）、`SCAN_WORKERS`（`scan` 算锐度的并行进程数，默认 3，即 4 核留 1 核）。

**输出格式**：采集进度只占一行（终端里用 `\r` 覆写）；完成后按 `focus_absolute` 升序打印 `值  锐度` 表。表格走 stdout、进度走 stderr，`./focus_set.sh scan ... 2>/dev/null` 可只取纯表。

**`scan` 的耗时构成**：各档采集必须串行（马达一次只能停在一个位置），只有「解码 + sobel」（16MP 约 0.8 s/帧）能并行。实测十档串行 20.5 s、三核 16.7 s，1.23 倍；同一批 jpg 在 1 / 3 / 4 路下算出的 sobel 逐位相同，并行不改数值。

**怎么读 scan 的结果**：

| 现象 | 判断 | 动作 |
|---|---|---|
| 峰值在中段，两侧单调下降 | 可信曲线 | `set 峰值` → `grab_frame.sh` 目检 → `save` |
| 峰值贴在区间边界 | 真最优在区间外 | 扩大区间重扫 |
| 一段数值几乎相同 | 写值被忽略（AF 在抢） | 确认 `status` 里 `focus_auto=0`，重扫 |
| 忽高忽低不连续 | 采样被污染 | 停掉常开流、确认设备空闲后重扫 |

---

## 五、`grab_stream.sh`（常开流，连拍用）

```
./grab_stream.sh start [--size 4656x3496] [--focus N|auto] [--warm 6]
./grab_stream.sh photo [--out 路径] [--min-sharp N]
./grab_stream.sh status
./grab_stream.sh stop
```

| 参数 | 默认 | 作用 |
|---|---|---|
| `--size` | `4656x3496` | 起流分辨率。写 `WxH`，会转成 `capture -s` |
| `--focus N` | 空 | 本次流临时锁到 N（不写存档）；写 `auto` 则保持自动对焦 |
| `--warm` | `6` | 锁焦前让 AF 跑几秒（<4 秒实测锁不上） |
| `--out`（photo） | 空 | 指定输出路径；默认 `photo/<YYYYMMDD_HH>/<时间戳>_mjpg-stream.jpg` |
| `--min-sharp`（photo） | `0` | 中心区 sobel 下限，低于它返回 `5`（`0` = 只报数不判定）。量纲同 `center sobel` / `scan` 表 / `ref-sobel`；图已落盘，不删 |

**运行态**：`/dev/shm/uvc_mjpg.jpg`（最新帧）、`.state`（帧数/帧率）、`.pid`、`.log`。

**顺序**：`start`（内部自动 `focus_set.sh apply`）→ `photo`（可多次）→ `stop`。`start` 末尾会等一帧"锁焦之后才写入"的新帧，避免拿到旧帧（实测差一倍）。

**返回码**：`0` 成功 / `2` 起流或取帧失败 / `3` 没在运行 / `5` 锐度未达标。

---

## 六、`grab_frame.sh`（单帧，拍一张就走）

```
./grab_frame.sh [--size 4656x3496] [--focus N|auto] [--warm 6]
                [--out 路径] [--min-sharp N] [--keep-stream]
```

| 参数 | 默认 | 作用 |
|---|---|---|
| `--size` | `4656x3496` | 同 `grab_stream.sh` |
| `--focus` | 空（用存档） | 临时指定马达位置 |
| `--warm` | `6` | 锁焦预热秒数 |
| `--min-sharp` | `0` | 锐度门槛，不达标返回 `5` |
| `--keep-stream` | 关 | 拍完不关流，后续可继续 `grab_stream.sh photo` |

内部流程：`grab_stream.sh start` → （自动锁焦）→ `photo` → 若本次是它起的流则 `stop`。
**若流已在跑，它只拍不关**，不会打乱你已有的会话。

**返回码**：`0` / `2` / `3`（其它常开流占用）/ `5`。

---

## 七、`bench.sh`（参数记录 + 性能基准）

```
./bench.sh [--sizes "1920x1080 4656x3496"] [--repeat 3] [--warm 5]
```

| 参数 | 默认 | 作用 |
|---|---|---|
| `--sizes` | 本方法预设两档 | 要测的分辨率列表，空格分隔 |
| `--repeat` | `3` | 每档重复次数（取多次看波动） |
| `--warm` | `5` | 每次锁焦的预热秒数 |

输出：`photo/bench.csv`（追加一行/次）、`photo/bench_mjpg.md`（表格）、`photo/bench/`（每次的成品图）。

CSV 字段：`ts,method,size,elapsed_s,bytes,bpp,sobel,cpu_pct,rss_kb,file`。

**读法**：`elapsed_s` 看节拍，`bpp` 看压缩狠不狠，`sobel` 只在同 `size` 之间比，`rss_kb` 决定能否常驻。

---

## 八、返回码汇总

| 码 | 含义 | 常见原因 |
|---|---|---|
| 0 | 成功 | — |
| 1 | 参数错误 | 拼错参数名、缺少取值 |
| 2 | 抓拍/起流失败 | 相机被占用、掉线、`capture` 不存在 |
| 3 | 没在运行 / 设备被占 | 没 `start` 就 `photo`；别的常开流占着 |
| 4 | 分辨率探测失败 | 相机不支持该格式，或 `ffmpeg` 缺失 |
| 5 | 锐度未达标 | 没锁上焦 / 工作距离变了 |
| 7 | 无完整帧 | 帧尾没有 FFD9，通常是设备异常或 `--min-size` 过大 |

---

## 九、调试配方

**A. 只想要一张清楚的图（最快路径）**

```sh
./focus_set.sh status                 # 确认有存档、设备空闲
./grab_frame.sh                       # 起流→锁焦→拍→关，8~10 s
```

**B. 想自己判断焦距好不好**

```sh
./grab_stream.sh start --size 4656x3496   # 先起 16MP 常开流，等 AE 收敛
./focus_set.sh scan 380 470 10           # 流内逐档扫，每档约 1.8 s
./focus_set.sh set 410                   # 设到峰值
./grab_stream.sh photo                   # 拍一张目检（流不关）
./focus_set.sh save 我的机位              # 满意再存
./grab_stream.sh stop
```

**C. 要连拍 / 反复试参数**

```sh
./grab_stream.sh start                # 起流 + 自动锁焦（约 8 s）
./grab_stream.sh photo                # 每次 0.4~0.7 s
./grab_stream.sh stop
```

**D. 比较本方法不同档位**

```sh
./bench.sh --sizes "1920x1080 3264x2448 4656x3496" --repeat 2
```

---

## 十、故障速查

| 现象 | 原因 | 处理 |
|---|---|---|
| `起流失败` 且日志为空 | 相机被别的进程占着 | `./grab_stream.sh stop`；或 `stream.sh stop`（方法③） |
| 拿到 1080p 却以为是 16MP | `capture` 的 `-f` 是"强制格式"开关，尺寸要 `-s` | 已在脚本内修正；自写命令时注意 |
| sobel 只有 20 出头（同分辨率应 40+） | 拿到锁焦前的旧帧 | 已由 `start` 的"等新帧"逻辑兜住；自写脚本时需自己等 |
| 锁完更糊 | 存档值对应的是旧机位 | 重新 `scan` + `save` |
| `--pick sharp` 仍挑到软片 | `--window` 太小，窗口内对焦未稳 | 加大 `--window 30`，或改用 `grab_stream.sh` |
