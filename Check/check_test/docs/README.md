# check_test 文档索引

`check_test` 是工件缺陷检测系统的**当前开发验证工程**，位于 `/home/ztl/program/Check/check_test`。

## 版本关系（以板端实际为准）

```
check_main                        生产基线（2026-11-17 由 Check_demo 改名）
      │  派生
      ▼
check_test                        当前开发工程（推理：rknn_model_zoo / YOLOv5）
      │  验证通过后按日期留存
      ▼
check_test.old.YYYYMMDD           历史稳定版本，各自独立可运行
    ├── .old.1120                 YOLOv5（rknn_model_zoo）
    ├── .old.1125                 YOLOv8（rknn_model_zoo_v8）
    └── .old.1128                 YOLOv8（rknn_model_zoo_v8）
```

四个版本均有 `build/check_test`，可独立编译运行。**改动只在 `check_test` 内进行**，
历史版本只读，不回改。

## 文档清单

| 文件 | 内容 | 什么时候看 |
|---|---|---|
| `01_编译手册.md` | 工具链、依赖、编译命令、产物、常见编译错误 | 第一次上手、改代码后、换机器 |
| `02_启动与运行手册.md` | 六种启动方式、参数表、预检做了什么、运行准入清单（WSL→板端→守护）、退出码、日志、故障速查、历史错误台账 | **每次启动前** |
| `03_维护手册.md` | 目录结构、兄弟目录说明、四份配置字段、图片生命周期、备份边界与已知坑、NPU 环境规则、Oops 事件复盘、巡检清单、禁止事项、交接要点 | 日常运维、故障处理、交接 |
| `04_检测业务流程.md` | 探头/PLC 信号链路、状态机与四类边界、线程模型、判定口径、`--flow-test` 仿真 | 改业务流程、接硬件、接数据库前 |
| `05_框架说明.md` | 分层原则与判断口径、实际目录结构、`main.cpp` 编排、启停顺序、消息与自动流程走向、线程模型、新增模块标准动作、当前未做 | 改架构、加模块、定位问题在哪一层 |

## 一页纸速查

```bash
cd /home/ztl/program/Check/check_test

./build.sh                              # 编译（-j3）
./build/check_test --preflight          # 只读预检，不启动任何线程
./build/check_test --selftest           # 全链路自检后退出
./build/check_test --inspect            # 真拍一次：送料→拍照→AI→落盘→退料，然后退出
./build/check_test --flow-test          # 无 PLC/电机时：仿真产线跑完整条自动流程后退出
./build/check_test --stub               # 全桩模式：无相机/PLC/探头/电机也能常驻（仅开发自测）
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

## 文档维护约定

- **本目录是本工程唯一的文档入口**，不再依赖 Windows 侧的 `G:\Check\docs\`（该目录已于 2026-12-01 合并进本目录并删除）。
- 目录结构、编译方式、启动参数发生变化时，必须同步更新对应手册，且描述以**板端实际**为准。
- 已发生的错误登记在 `02_启动与运行手册.md` 第十节台账里，**只增不删**；修复后在条目里补日期，不删除原记录。
