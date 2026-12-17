# check_cam_1125 — 数据集采集专用

从 `check_test.old.1125` 里抽出的**只有相机**的最小工程：跑一次，拍一张，退出。

不做 AI 推理、不判定、不清理旧图。拍下来的照片会一直保留，直接当数据集用。

## 编译

```bash
cd /home/ztl/program/Check/check_cam_1125
mkdir -p build && cd build
cmake ..
make -j4
```

## 运行

```bash
cd /home/ztl/program/Check/check_cam_1125
./build/check_cam_1125
```

跑到结束就拍完了，正常返回码 `0`。stdout 最后会单独打一行**纯路径**，方便脚本直接取：

```
/home/ztl/program/Check/check_cam_1125/photo/raw/front/20261125_15/20261125_150550_563_cam_front.jpg
本次拍摄 1 张，失败 0 台
```

可选参数：

```bash
./build/check_cam_1125 --config-dir /path/to/config   # 换配置目录
./build/check_cam_1125 --log-dir /path/to/log         # 换日志目录
./build/check_cam_1125 --root /path/to/root           # 手工指定项目根
```

## 照片在哪

```
photo/raw/front/<YYYYMMDD_HH>/<YYYYMMDD_HHMMSS_mmm>_cam_front.jpg
```

目录结构和命名与 1125 **完全相同**。图上左上角有蓝色时间水印（32px、透明背景），
**秒部分与文件名一致**（同一个时间基准生成，已实测 `150550` ↔ `150550_563`）。

## 参数

全部沿用 `config/devices.json`，该文件与 1125 逐字节一致。常用的几个：

| 配置项 | 含义 |
|---|---|
| `serial.device` | 相机节点，如 `/dev/ttyACM0` |
| `serial.baudrate` | 波特率，默认 921600 |
| `camera.resolution` | 分辨率，默认 `IMAGE_SIZE_2560_1440` |
| `camera.retry` | 拍照失败重试次数，默认 3 |
| `camera.encoding_wait_ms` | 等相机编码时间，默认 600 |
| `osd.enable` | 是否叠时间水印 |
| `osd.x` / `osd.y` | 水印位置（当前 0/0，左上角） |
| `osd.font_type` | 0=16px，1=24px，2=32px |
| `osd.color` / `osd.bk_color` | 字色 / 背景色（RGB555，`65534`=透明） |

改完**不用重新编译**，下一次运行就生效。

## 采集数据集

想连续采，直接循环：

```bash
cd /home/ztl/program/Check/check_cam_1125
for i in $(seq 1 50); do
    ./build/check_cam_1125 | tail -1 >> shots.txt
    sleep 2
done
```

`shots.txt` 里就是 50 张照片的绝对路径，可以直接喂给标注工具。

注意：本程序**没有**存储清理逻辑，不会自动删任何图。占满磁盘时需手工整理。

## 常见问题

| 现象 | 原因 | 处理 |
|---|---|---|
| 第一次跑要等 2~10 秒 | 相机刚插上，内部固件还没起来 | 正常。程序自动握手等待，最多 15 秒 |
| `握手失败：xxxms 内尝试 N 次均无应答` | 相机没插好、或串口被别的程序占着 | `ls /dev/ttyACM*`；`fuser /dev/ttyACM0` 看占用 |
| `open(/dev/ttyACM0) 失败` | 设备节点不存在 | 重新插拔，等 USB 枚举完成 |
| `没有启用的串口相机` | `devices.json` 里相机 `enabled` 都是 false | 把要用的相机改成 `enabled: true` |
| 图上没有时间 | `osd.enable=false`，或 OSD 下发失败 | 看日志有没有「设置 OSD 时间水印失败」 |
| 左上角有重叠乱码 | 相机里有其它 OSD 行残留 | 本程序每次会关闭其余 3 行；若仍出现，查是否别的程序在设 OSD |

## 和 1125 的关系

相机相关代码是 1125 的**原样复制，未改一行**：

- `src/data_layer/device/serial_camera_device.cpp` + 头文件
- `src/data_layer/device/device_base.cpp` + 头文件
- `src/data_layer/device/network_gateway_service.cpp` + 头文件
- `src/common/**`（配置解析、路径、日志、缓冲）
- `config/**`

1125 那边将来改了相机，把上面这些覆盖过来、重新 `make` 即可。

本工程只有 `src/main.cpp` 是新写的（约 150 行），负责"加载配置 → 逐台相机拍一张 → 打印路径"。
