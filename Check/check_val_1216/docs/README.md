# check_val 文档索引

> **本版本 = 单核串行基线版**（由 `check_test_1216` 瘦身/改名而来；`docs/` 的上一级目录，目录名可任意）
>
> | 项 | 状态 |
> |---|---|
> | 来源 | 由 `check_test.old.1128`（2026-12-16）复制改造：按机位策略、15 类新模型、8 机位 raw 目录 |
> | 推理模型 | `models/yolov8_check_fp_1216.rknn`（默认，15 类）+ `models/yolov8_check_i8_1216.rknn`（int8 备选）；类别文件 `models/check_labels_list.txt` |
> | 机位 | `photo/raw/<机位>/`：`top_rear top_front top back left right right_rear left_front` |
> | 入口 | `--capture` 实时抓拍；`--capture_old` 批量识别 `photo/raw/<机位>/`（不使用相机，`images/` 只复制不修改） |
> | 类别数 | demo `OBJ_CLASS_NUM=15`，已重编；改类数需改 `postprocess.h` 并重编 demo |
> | 超时 | 12MP 手机图单张约 13~15 s（读图+推理+两张 PNG），`engine.timeout_ms=60000` |
> | 批量速度 | **单核串行**（无 `batch` 配置）：90 张 4096×3072 约 20 分 43 秒；三核版约 6 分 52 秒 |
> | 路径可移植性 | 项目整体复制/改名/搬移后可编译可运行：根目录由 `/proc/self/exe` 推导；`build.sh` 自动识别旧 `build/` 缓存并重编；详见 `04` 的 4.6 节与 `05` |

> **角色：单核串行基线版** —— 与三核并行版（同级 `check_test_1216` / `check_test_1217`）的区别是 `--capture_old` 未并行化（无 `batch.workers` / 绑核逻辑），其余模型、配置一致，用于并行改造前后的结果对照与回归验证。本目录当前为**精简骨架**：保留源码/配置/模型/`third_party`/`build.sh` 与 `photo/raw/` 8 个空机位目录；`build/`、`log/`、`photo/result*` 在首次编译/运行时自动生成。

## 文档清单

| 文件 | 内容 | 什么时候看 |
|---|---|---|
| `01_编译手册.md` | 工具链、依赖、编译命令、产物、常见编译错误（历史基线文档，部分内容为旧版描述） | 第一次上手、改代码后、换机器 |
| `02_启动与运行手册.md` | 启动参数、推荐启动方式、退出码、暂停标记处理、日志（历史基线文档，部分内容为旧版描述） | **每次启动前** |
| `03_维护手册.md` | 目录结构、配置说明、图片分区与清理、设备增删、故障排查、巡检清单（历史基线文档，部分内容为旧版描述） | 日常运维、故障处理、交接 |
| `04_拍照识别验证.md` | 识别结果、标签策略、换模型、批量识别原理与验证记录（历史基线文档，部分内容为旧版描述） | 查口径、核对行为时 |
| `05_批量图片识别日常操作手册.md` | **本版（单核）仅放图批量识别**的日常流程：放图→编译→预检→`--capture_old`→核对→取结果→清理（当前口径，优先看这份） | **每次只做图片识别时照做** |

> 说明：`01`–`04` 由旧版沿用，里头的路径/类数/性能描述（如旧目录名、12 类模型）属于历史记录；本版当前配置与操作以本页、`05` 及 `config/` 实际内容为准。

## 一页纸速查

```bash
cd <项目根目录>                         # 即本目录 docs/ 的上一级（含 config/system.json、build.sh）；目录名任意

./build.sh                              # 编译（-j3）；首次/复制/改名后先执行
./build/check_test --preflight          # 只读预检，不启动任何线程
./build/check_test --selftest           # 全链路自检后退出
./build/check_test --capture_old        # 仅图片批量识别：先把图放 photo/raw/<机位>/，详见 05
# 结果图两张：photo/result（类别+置信度）与 photo/result_defect（统一"有缺陷"）
./third_party/tools/run_guard.sh        # 推荐：守护启动（预检+崩溃落盘+不自动重启）
./third_party/tools/run_guard.sh --check   # 只预检不启动
```

出问题卡住时的第一反应：

```bash
cat third_party/runtime/PAUSED            # 为什么停的
ls -t third_party/runtime/crash_*.txt     # 最近崩溃报告
tail -50 log/check_test.log               # 最后 50 行日志
```

## 三条硬规矩

1. **改完代码先在本机 WSL 编译 + 自检通过，再上板。** 板子不是编译机。
2. **推理链路出过内核 Oops，动 NPU 前必须先 `--preflight`，通过才允许跑。**
3. **出现 `Internal error: Oops` 立即停止，断电重启，不要连续重试。**

## 与其他文档的关系

- 故障台账、运行前检查清单、历史事件：`G:\Check\docs\`（Windows 侧）
- 本目录只写 **check_test 自身的编译 / 启动 / 维护**，不重复架构设计内容。
