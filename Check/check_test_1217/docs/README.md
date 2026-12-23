# check_test 文档索引

> **本版本 = 三核并行版**（由 `check_test_1216` 复制/改名来的副本均适用，如 `check_test_1217`；不要在文档里写死目录名，命令统一在**项目根目录**执行，即 `docs/` 的上一级）
>
> | 项 | 状态 |
> |---|---|
> | 来源 | 由 `check_test.old.1128`（2026-12-16）复制改造：按机位策略、15 类新模型、8 机位 raw 目录 |
> | 推理模型 | `models/yolov8_check_fp_1216.rknn`（默认，15 类）+ `models/yolov8_check_i8_1216.rknn`（int8 备选）；类别文件 `models/check_labels_list.txt` |
> | 机位 | `photo/raw/<机位>/`：`top_rear top_front top back left right right_rear left_front` |
> | 入口 | `--capture` 实时抓拍；`--infer` 批量识别 `photo/raw/<机位>/`（不使用相机，`images/` 只复制不修改） |
> | 类别数 | demo `OBJ_CLASS_NUM=15`，已重编；改类数需改 `postprocess.h` 并重编 demo |
> | 超时 | 12MP 手机图单张约 0.5 秒级（3 workers 实测平均 0.535 秒/张；默认 JPEG15/4:4:4；若改 PNG 约 13~15 秒），`engine.timeout_ms=60000` |
> | 批量并行 | `--infer` 默认 3 个 worker 并行（`ai.json → batch.workers`）；4 核时 worker 绑 CPU1/2/3、主线程留 CPU0；105 张 12MP 图实测 56.125 秒（当前 JPEG15/4:4:4；历史 90 张 q100 约 59 秒；PNG 约 7 分钟；单核基线 `check_val_1216` 约 20 分 43 秒） |
> | 对照基线 | `check_val_1216`（同级目录）：改造前单核串行副本，用于核对并行后输出一致 |
> | 路径可移植性 | 项目整体复制/改名/搬移后可编译可运行：根目录由 `/proc/self/exe` 推导（不认目录名）；`build.sh` 自动识别旧 `build/` 缓存并重编；详见 `03` 与 `04` 的 5.1 节 |

`check_test` 是工件缺陷检测系统的**开发验证工程**，位于版本推进链的第二段：

```
check_base（基线相机代码，只读，任何情况都不改）
      ↓
check_main（生产主线）
      ↓
check_test（本工程：开发 + 验证）
      ↓
check_val（长期验证）→ check_main（回归生产）→ check_MMDD（备份）
```

## 文档清单

| 文件 | 内容 | 什么时候看 |
|---|---|---|
| `01_编译手册.md` | 工具链、依赖、编译命令、产物、常见编译错误 | 第一次上手、改代码后、换机器 |
| `02_启动与运行手册.md` | 启动参数、推荐启动方式、退出码、暂停标记处理、日志 | **每次启动前** |
| `03_维护手册.md` | 目录结构、配置说明（当前 1217）、图片分区与清理、备份、NPU 环境、巡检清单 | 日常运维、故障处理、交接 |
| `04_拍照识别验证.md` | 拍照/批量识别流程、产物与格式、标签策略/ROI/中文标注/字号、批量行为与实测 | 查口径、核对行为时 |
| `05_批量图片识别日常操作手册.md` | **仅放图批量识别**的日常流程：放图→预检→`--infer`（可 `--position <机位>` 只跑单机位）→核对→取结果→清理；含 ROI、中文标注与字号配置 | **每次只做图片识别或改规则时照做** |

## 一页纸速查

```bash
cd <项目根目录>                         # 即本目录 docs/ 的上一级（含 config/system.json、build.sh）；目录名任意

./build.sh                              # 编译（-j3）
./build/check_test --preflight          # 只读预检，不启动任何线程
./build/check_test --selftest           # 全链路自检后退出
./build/check_test --infer        # 仅图片批量识别：先把图放 photo/raw/<机位>/，详见 05
./build/check_test --infer --position left   # 只重跑 left 机位（不移动其他机位原图）
# 结果图两张（默认 .jpg，JPEG15/4:4:4；可改 JSON 选 png 或调质量）：photo/result（类别+置信度）与 photo/result_defect（红框+中文 label_texts，当前字号 128px）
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
