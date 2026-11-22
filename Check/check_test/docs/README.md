# check_test 文档索引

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
| `03_维护手册.md` | 目录结构、配置说明、图片分区与清理、设备增删、故障排查、巡检清单 | 日常运维、故障处理、交接 |
| `04_检测业务流程.md` | 检测流程写在哪个类、状态机、调用链、定时器与业务的关系、判定口径、后续待补实现 | 改业务流程、接硬件、接数据库前 |

## 一页纸速查

```bash
cd /home/ztl/program/Check/check_test

./build.sh                              # 编译（-j3）
./build/check_test --preflight          # 只读预检，不启动任何线程
./build/check_test --selftest           # 全链路自检后退出
./build/check_test --inspect            # 真拍一次：送料→拍照→AI→落盘→退料，然后退出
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
