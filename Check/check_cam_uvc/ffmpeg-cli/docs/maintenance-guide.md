# 方法③维护手册 — 纯 ffmpeg 命令行

---

## 一、依赖检查（没有编译，只有依赖）

```bash
ffmpeg -version | head -1                 # 板端 4.2.7
ffmpeg -hide_banner -filters | grep -q signalstats && echo 滤镜OK
ffmpeg -hide_banner -devices | grep v4l2  # 应有 v4l2 输入设备
```

三个都在，本方法就能用。**版本过低（< 3.x）可能没有 `select` 滤镜的多帧语义**，实测 4.2.7 正常。

| 脚本 | 依赖 |
|---|---|
| `grab_frame.sh` / `grab_stream.sh` | ffmpeg（档位枚举也用 ffmpeg 的 `-list_formats`，无额外依赖） |
| `stream.sh` | ffmpeg |

---

## 二、目录里每个文件是干什么的

| 文件 | 作用 |
|---|---|
| `grab_frame.sh` | 一次抓一张：`grab_stream.sh start` → 锁焦 → `photo` → `stop` |
| `stream.sh` | 常开流守护：`start/status/photo/stop` 四个子命令 |
| `docs/` | 本目录两篇文档 |

没有 `src/`、没有 `build/` —— 这是唯一不用编译的方法。

---

## 三、常开流的生命周期管理

```bash
./stream.sh start        # 起流
./stream.sh status       # 看一眼
./stream.sh stop         # 停流（一定要停，否则相机被独占）
```

**残留检查**（异常断电/强杀后）：

```bash
ls -l /dev/shm/uvc_stream.*      # 有 .pid 但进程不在，就是残留
ps | grep -c '[f]fmpeg'          # 有没有 ffmpeg 还在跑
rm -f /dev/shm/uvc_stream.pid    # 确认没有进程后清掉
```

**掉线处置**：`status` 报"没在运行"但你以为在跑，说明 ffmpeg 退出了：

```bash
cat /dev/shm/uvc_stream.log      # ffmpeg 最后的报错
dmesg | tail -20                 # USB 有没有掉
./stream.sh start                # 重新起
```

---

## 四、排障表

| 现象 | 原因 | 处理 |
|---|---|---|
| `ffmpeg 抓拍失败` | 设备被占用 / 不支持该档 / 权限 | 先 `./stream.sh stop`；`--list` 查档位；`ls -l /dev/video*` |
| `Cannot open video device` | 相机没插 / 权限 | `lsusb`；用户是否在 `video` 组 |
| `50 次重试仍拿不到完整帧` | 相机掉线，或 `-update 1` 一直卡在半帧 | 看 `/dev/shm/uvc_stream.log`；`dmesg`；重插相机 |
| `无法自动探测分辨率` | ffmpeg 枚举失败 | `ffmpeg -f v4l2 -list_formats all -i /dev/video0` 手工看，或用 `--width/--height` |
| 常开流起来但 `photo` 出的图很亮/发白 | `start --wait` 给太小，AE 没收敛 | `./stream.sh stop && ./stream.sh start --wait 5` |
| 常开流吃满一个核 | 分辨率太高、帧率太高 | 降低档位；或改用方法①（用完即释放，不常驻） |
| 起流后别的方法报"设备忙" | 常开流占着 `/dev/video0` | `./stream.sh stop` |
| `photo` 出来的图是半帧 | 极端情况下的覆盖窗口 | 脚本已重试 50 次；仍失败说明相机卡了，重启流 |

---

## 五、为什么这几条命令这么写（改之前先读）

1. **`-c:v copy`**：相机输出的就是 JPEG，直接搬字节 → 画质零损失、CPU 极低（4.7%）。
   去掉它会变成软编码，CPU 上去、画质下降。
2. **`-f image2 -update 1 <同一个文件>`**：让 ffmpeg 反复覆盖同一个文件，
   外部程序随时能读"最新一帧"。代价是存在半帧窗口 → 所以 `photo` 必须校验尾部 `FFD9` 并重试。
3. **`-c:v copy -t 3`**：不重编码，只写 3 秒然后退出；注意 ffmpeg 读 v4l2 是满帧率（30fps），
   3 秒≈90 帧，正好跨过自动曝光收敛段。`-t 2` 实测仍偏亮（YAVG 157），`-t 1` 更亮（181）。
4. **`-vsync 0`**：不做帧率同步，保证只出 1 帧就是那一帧。
5. **运行态文件放 `/dev/shm`**：内存盘，写最新帧不磨损 eMMC；同时保证任何 cwd 都能找到。

---

## 六、巡检清单

| 频率 | 检查 |
|---|---|
| 每次连拍前 | `./stream.sh status` 确认在跑、帧完整 |
| 连拍后 | `./stream.sh stop`（**必须**），或确认别的方法不用相机 |
| 每天 | `ls -l /dev/shm/uvc_stream*`（不该有残留 pid）；`du -sh photo/*` |
| 掉线后 | `dmesg | tail` 记 USB 复位次数；频繁掉线优先换线/换口 |

---

## 七、禁止事项

| 禁令 | 原因 |
|---|---|
| 不在常开流运行时再跑方法①②③ | 相机被独占，会报"设备忙" |
| 不用 `kill -9` 停流（除非脚本 `stop` 失败） | 会留下半帧文件和 pid 残留 |
| 不把常开流当"交付采集"手段 | 首帧/收敛状态不可控，交付图要可复现 → 用方法① |
| 不把 `-c:v copy` 改成软编码 | CPU 与画质双输 |
