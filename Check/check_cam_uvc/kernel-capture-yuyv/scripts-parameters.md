# 方法② kernel-capture-yuyv —— 脚本参数手册

> 位置：本文件与所有 `.sh` 同级。
> 方法本质：内核官方 `capture` 采 **YUYV 裸帧**（每像素 2 字节，4:2:2）→ 按固定帧长切帧 → ffmpeg 编码成 JPEG（`-q:v 2`）。

**本方法的硬边界（先看这条，省得白折腾）**：USB2 带宽下 YUYV 只跑得动 1080p。
4656×3496 单帧 32.5 MB，远超 USB2 的约 24 MB/s，`capture` 会在 8 秒 `select` 超时后退出。
要 16MP 请走方法①或③。

---

## 一、调试总则（五条铁律）

1. **`/dev/video0` 同时只能被一个程序占用**；跑之前 `./grab_stream.sh status` 或查 `/proc/*/fd`。
2. **先 `status` 再动手**（`focus_set.sh status`）。
3. **sobel 只在同分辨率之间可比**。
4. **锁焦必须在有流时做**；关流后马达归位。
5. **报错先看返回码**（文末汇总表）。

---

## 二、脚本清单

| 脚本 | 一句话 | 占相机 | 关流 |
|---|---|---|---|
| `build.sh` | 编译 `build/capture`（YUYV 版） | 否 | — |
| `focus_set.sh` | **手动设/扫/存焦距**（推荐入口） | 扫描时占 | 自己关 |
| `grab_stream.sh` | **常开流**取帧（连拍） | 是（持续） | 手动 stop |
| `grab_frame.sh` | **单帧**取图 | 是 | 自己关 |
| `bench.sh` | 参数记录 + 性能基准 | 是 | 自己关 |

---

## 三、`build.sh`

| 用法 | 作用 |
|---|---|
| `./build.sh` | 编译 `build/capture` |
| `./build.sh clean` | 删除 `build/` |

---

## 四、`focus_set.sh`（手动设焦距，推荐入口）

```
./focus_set.sh status | set N | auto | scan [lo] [hi] [step] [settle_s] | save [备注] | apply [--warm N] | show
```

| 子命令 | 参数 | 作用 |
|---|---|---|
| `status` | — | 相机身份、当前焦点、本机存档、是否被占 |
| `set N` | 1–1023 | 写马达位置并读回 |
| `auto` | — | 交回自动对焦 |
| `scan lo hi step [settle]` | 区间、步长、每档等待秒数 | **有流时流内逐档扫**（推荐）；无流时降级 720p 5 帧短流，仅粗定位 |
| `save [备注]` | 备注可选 | 按相机身份写入 `focus_profiles.conf` |
| `apply [--warm N]` | 默认 6 | 按存档锁焦，`grab_*` 内部自动调用 |
| `show` | — | 打印存档表 |

**环境变量**：`DEV` / `FOCUS_PROF` / `UVC_TMPDIR` / `SCAN_WORKERS`（`scan` 算锐度的并行进程数，默认 3）。

**输出格式**：采集进度只占一行（终端里用 `\r` 覆写）；完成后按 `focus_absolute` 升序打印 `值  锐度` 表。表格走 stdout、进度走 stderr。

**`scan` 的耗时构成**：采集串行、算锐度并行；同一批 jpg 在 1 / 3 / 4 路下算出的 sobel 逐位相同。

**读表规则**：峰值在中段→可信；峰值贴边界→扩区间重扫；整段近似相同→写值被 AF 抢（检查 `focus_auto`）。

> 注意：本方法的 `scan` 也是用 1280×720 MJPG 短流做的探针（UVC 控制项与像素格式无关），
> 所以用方法②拍照时，**扫出来的值同样有效**。

---

## 五、`grab_stream.sh`（常开流，连拍用）

```
./grab_stream.sh start [--size 1920x1080] [--focus N|auto] [--warm 6]
./grab_stream.sh photo [--out 路径] [--min-sharp N]
./grab_stream.sh status
./grab_stream.sh stop
```

| 参数 | 默认 | 作用 |
|---|---|---|
| `--size` | `1920x1080` | 起流分辨率（本方法不建议超过 1080p） |
| `--focus N` | 空 | 本次流临时锁到 N；`auto` 保持自动 |
| `--warm` | `6` | 锁焦前 AF 预热秒数 |
| `--out`（photo） | 空 | 指定输出；默认 `photo/<YYYYMMDD_HH>/<时间戳>_yuyv-stream.jpg` |
| `--min-sharp`（photo） | `0` | 中心区 sobel 下限，低于它返回 `5`（`0` = 只报数不判定）。量纲同 `center sobel` / `scan` 表；图已落盘，不删 |

**与 MJPG 的差别**：常开流把"最新裸帧"（1920×1080×2 = 4,147,200 字节）放 `/dev/shm/uvc_yuyv.raw`，
`photo` 时才用 ffmpeg 转一次 JPEG，所以每张比方法①多约 0.2–0.4 秒。

**返回码**：`0` / `2` / `3` / `5`。

---

## 六、`grab_frame.sh`（单帧）

```
./grab_frame.sh [--size 1920x1080] [--focus N|auto] [--warm 6]
                [--out 路径] [--min-sharp N] [--keep-stream]
```

参数语义同 `grab_stream.sh`，默认 `--size 1920x1080`。
流程：起流 → 锁焦 → 取一张 → 关流；流已在跑时只拍不关。

**返回码**：`0` / `2` / `3` / `5`。

---

## 七、`bench.sh`

```
./bench.sh [--sizes "1280x720 1920x1080"] [--repeat 3] [--warm 5]
```

输出 `photo/bench.csv`、`photo/bench_yuyv.md`、`photo/bench/`。
字段：`ts,method,size,elapsed_s,bytes,bpp,sobel,cpu_pct,rss_kb,file`。
注意 YUYV 的 `bpp` 会接近 0.9（因为最终 JPEG 由 ffmpeg `-q:v 2` 编码，与方法①的相机 JPEG 不同源）。

---

## 八、返回码汇总

| 码 | 含义 | 常见原因 |
|---|---|---|
| 0 | 成功 | — |
| 1 | 参数错误 | — |
| 2 | 抓拍/起流失败 | 高像素档 `select timeout`、设备被占、掉线 |
| 3 | 没在运行 / 设备被占 | 没 `start` 就 `photo` |
| 4 | 分辨率探测失败 | 相机无 YUYV 档 |
| 5 | 锐度未达标 | 没锁上焦 / 距离变了 |
| 7 | 无完整帧 | 裸帧长度不足 `W*H*2` |

---

## 九、调试配方

**A. 只要一张 1080p 图**

```sh
./grab_frame.sh                       # 约 10~12 s
```

**B. 调焦**

```sh
./grab_stream.sh start --size 1920x1080   # 本方法只在 1080p 能稳定锁焦
./focus_set.sh scan 380 470 10           # 流内逐档扫，每档约 1 s
./focus_set.sh set 410
./grab_stream.sh photo
./focus_set.sh save 我的机位
./grab_stream.sh stop
```

**C. 连拍**

```sh
./grab_stream.sh start
./grab_stream.sh photo               # 每张约 0.8~1.2 s（含 JPEG 编码）
./grab_stream.sh stop
```

**D. 明确要 16MP**

不在本方法做，直接换：

```sh
../kernel-capture-mjpg/grab_stream.sh start --size 4656x3496
```

---

## 十、故障速查

| 现象 | 原因 | 处理 |
|---|---|---|
| `select timeout` / rc=2 | 分辨率超出 USB2 带宽 | 降到 1920×1080；16MP 换方法①③ |
| 图偏亮/发白 | 挑帧窗口没跨过 AE 收敛 | 加大 `--count` 到 32，或调 `--target-luma` |
| 体积特别大（>1 MB 的 1080p） | `--quality` 太小（数字小=质量高） | 调大 `--quality` 到 3–4 |
| 每张要 1 秒以上 | 本方法要编码 JPEG，属正常 | 要更快用方法①（相机直出 JPEG） |
| sobel 忽高忽低 | 帧未稳定 | 用 `grab_stream.sh`（流内稳定）而非反复起流 |
