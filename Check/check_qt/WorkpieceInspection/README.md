# 工件视觉检测系统 V1.7.0 (Qt Widgets 工业检测界面)

为 **RK3568 / Ubuntu 20.04 (aarch64) / Qt 5.12.8** 编写的工件检测展示界面。
纯 Qt Widgets 实现（仅依赖 `core/gui/widgets`，板上已有，**装好编译器即可编译运行**），
相机采集 / NPU 推理 / 蜂鸣 / PLC 等外部能力全部以 **[集成点] 伪代码** 标注，装好对应库后填入即可。

> 版本与演进: 见 [CHANGELOG.md](CHANGELOG.md)（自 V1.0 起的完整轮次记录）。
> 上板验收: 见 [CHECKLIST.md](CHECKLIST.md)（六段 30+ 项逐条打勾）。

---

## 1. 需要安装的库（RK3568 板上执行）

```bash
# 必装: 编译工具链(板上已有 Qt 5.12.8 / qmake, 只缺编译器时装这个)
sudo apt update
sudo apt install -y build-essential

# 中文字体(若界面中文显示为方块/口口, 装一个中文字体)
sudo apt install -y fonts-wqy-zenhei

# —— 以下全部为可选, 对应"集成点", 装好后取消 .pro 中相应注释即可 ——
# 真实相机采集 / 图像处理:
sudo apt install -y libopencv-dev
# NG 声音报警:
sudo apt install -y libqt5multimedia5 libqt5multimedia5-dev
# PLC / Modbus 通讯(如需对接剔除机构、信号灯):
sudo apt install -y libmodbus-dev
# RK3568 NPU 推理(RKNN, 官方运行时): 从板卡厂商(Firefly/Rockchip)仓库安装
#   librknn-runtime 与 rknn-api 头文件, 并链接 -lrknnrt
```

## 2. 编译与运行

```bash
cd WorkpieceInspection
chmod +x build.sh
./build.sh                            # 等价于 qmake && make -jN
./build.sh with_opencv with_modbus    # 装好可选库后, 一条命令启用集成
./WorkpieceInspection                 # 窗口模式
./WorkpieceInspection -fullscreen     # 全屏(工控触摸屏推荐)

# 可选: 安装到 /opt 并设置开机自启
sudo make install                     # 二进制 → /opt/WorkpieceInspection/
sudo cp WorkpieceInspection.desktop /etc/xdg/autostart/   # 桌面环境自启
# 纯 framebuffer 无桌面环境: 用 systemd 服务开机自启(含崩溃自恢复)
sudo cp workpiece-inspection.service /etc/systemd/system/
sudo systemctl daemon-reload && sudo systemctl enable --now workpiece-inspection
```

无桌面环境(纯 framebuffer)运行：

```bash
# linuxfb:
QT_QPA_PLATFORM=linuxfb:fb=/dev/fb0 ./WorkpieceInspection -fullscreen
# 或 GPU 加速 eglfs:
QT_QPA_PLATFORM=eglfs ./WorkpieceInspection -fullscreen
# 触摸(如需 tslib 校准): export QT_QPA_EGLFS_PHYSICAL_WIDTH=154 ...
```

## 3. 界面功能

| 页面 | 内容 |
| --- | --- |
| 检测主画面 | 顶栏常驻「启动/停止检测」与「退出」; 相机画面(扫描动画/缺陷红框标注/NG红框闪烁/尺寸标尺/OK-NG 大判定)、右栏当前判定(编号/缺陷/耗时) + 六格统计(总数/节拍/OK/NG/良率/时长, 良率按 90%/80% 阈值着色)、左「检测记录表」(全部/仅NG/仅OK 筛选, 双击或右键回放) 与右「运行日志」并排常驻、底部「导出 / 下载」菜单; 回放带「回放」角标, 单击画面返回实时 |
| 运行日志 | 四级事件(信息/操作/注意/报警), 覆盖启停、改参、复位、清空、NG、导出等关键动作; 上限 500 条, 支持「仅报警/仅操作」筛选与 CSV 导出 |
| 统计分析 | 维度切换「按小时 / 按班次 / 按周」, 切换后下列四项同步跟随: 维度良率折线(24 小时 / 21 班 / 8 周)、缺陷帕累托图、分类明细(数量+占该区间 NG 比例)、分析摘要(含最好·最差时段); 另有零件级良率趋势(最近 120 件)与「导出本周 / 本月报表」按钮 |
| 报警记录 | NG 实时入表(最多500条, 断电持久化恢复)、按缺陷类型筛选、双击/右键回放运行期报警、复制工件编号、清空、CSV 导出(遵守筛选+汇总); 底部「NG 图像」墙保留最近 20 张画面缩略图, 双击放大 |
| 参数设置 | 双列布局: 节拍/合格率/公差/相机编号/蜂鸣/自启; 「质量停机与追溯」组含连续 NG 阈值、班次良率下限、操作员工号; MES 地址与开关。QSettings 持久化, 保存即生效; 配置导入/导出(自动剥离他机统计快照) |

快捷键: **F1~F4** 切换页面。检测数据为模拟生成（节拍、合格率、公差均可在"参数设置"页调整）。

### 3.1 导出 / 下载接口

界面入口: 主画面底部「导出 / 下载」菜单 + 运行日志面板右上「导出」按钮。

| 导出物 | 内容 | 界面动作 | 程序化接口 |
| --- | --- | --- | --- |
| 检测记录明细 | 最近 200 件: 时间/编号/判定/缺陷/公称·实测·公差/耗时, 末尾附统计汇总 | `exportInspectionLogDialog()` | `exportInspectionLog(path)` |
| 报警记录明细 | 遵守当前缺陷类型筛选, 附导出行数与报警总数 | `exportAlarmLogDialog()` | `exportAlarmLog(path)` |
| 周汇总报表 | 最近 7 天: 总量/良率/日均/最好·最差日/主要缺陷 + 逐日明细与合计 | `exportWeekReportDialog()`(主画面菜单 / 统计页按钮) | `exportPeriodReport(7, path)` |
| 月汇总报表 | 最近 30 天, 同上口径 | `exportMonthReportDialog()`(主画面菜单 / 统计页按钮) | `exportPeriodReport(30, path)` |
| 运行日志 | 界面事件日志全量(不受筛选影响), 便于追溯"谁在何时改了什么" | `exportEventLogDialog()` | `exportEventLog(path)` |
| 系统日志文件 | `~/WorkpieceInspection.log` 另存, 现场排障用 | `exportSystemLogDialog()` | `exportSystemLog(path)` |

约定: **path 为空 = 弹保存对话框; 传路径 = 静默写盘**, 返回 `bool`。因此定时任务、
上位机或 MES 可直接调用 `MainWindow::exportPeriodReport(30, "/data/report_month.csv")`
而不弹窗。全部导出物为 UTF-8 BOM 的 CSV, Excel/WPS 双击即开, 默认落地目录为
「下载」→「文档」→ 用户主目录。

> 周报/月报的数据源是**按日聚合的日桶**(`m_dayStats`, QSettings 持久化, 保留 62 天),
> 与看板用的 24 小时桶、120 件趋势图互不影响; 复位统计会一并清零日桶。

## 4. 接入真实设备（集成点索引）

经第 21/23/24 轮迭代，大部分集成通道已**真实化**，剩余必须由集成方实现的只有：

1. **检测算法** — `mainwindow.cpp → generatePart()`
   用真实算法输出填充 `PartResult`（结构在 `partdata.h`），缺陷 region 按
   帧尺寸归一化到 0~1；界面其余部分零改动。这是唯一的核心集成点
   （OpenCV 传统视觉思路见 4.2，RKNN 思路见 4.2）。
2. **NG 提示音升级**（可选）— `mainwindow.cpp → beepIfEnabled()`
   基础蜂鸣 `QApplication::beep()` 已默认生效；需要自定义音效时按
   函数内方案 A(QtMultimedia)/B(GPIO) 替换。

已真实化、开箱即用的部分：

| 通道 | 形态 | 启用方式 |
| --- | --- | --- |
| 相机画面显示 | `InspectionView::showFrame()` 真实槽 | connect 即可(见 4.1) |
| OpenCV 采集线程 | `camera_thread.h/.cpp` 真实实现 | `./build.sh with_opencv` |
| PLC 剔除信号 | `modbus_output.h/.cpp` 真实实现 | `./build.sh with_modbus` |
| 基础蜂鸣 | `QApplication::beep()` | 设置页勾选即生效 |

### 4.1 接入真实相机（OpenCV 采集线程——已提供真实实现）

工程内 **`camera_thread.h/.cpp` 就是采集线程的真实实现**（默认不参与编译）。
装好库后启用：

```bash
sudo apt install -y libopencv-dev
./build.sh with_opencv        # 推荐; 等价 qmake CONFIG+=with_opencv && make, 且自动清理旧目标
```

在 MainWindow 中连接（约 4 行）：

```cpp
#include "camera_thread.h"
// 成员: CameraThread *m_cam = nullptr;

m_cam = new CameraThread(0, this);                     // /dev/video0
connect(m_cam, &CameraThread::frameReady, m_view, &InspectionView::showFrame);
connect(m_cam, &QThread::finished, m_cam, &QObject::deleteLater);
m_cam->start();
// 停止(析构前): m_cam->stop(); m_cam->quit(); m_cam->wait();
// 回到模拟画面: m_view->clearFrame();
```

说明: 帧显示为等比缩放居中, **待机(尚无检测结果)时也实时预览**;
缺陷标注锚区自动切换到帧矩形——
算法只需把缺陷矩形按帧尺寸归一化到 0~1 填入 `PartResult` 即可对准。
注意 Qt 5.12 没有 `QImage::Format_BGR888`(5.14 起才有), 线程内已用
`cv::cvtColor(BGR2RGB)` + `Format_RGB888` 处理, 勿改动为 BGR888。

### 4.2 接入检测算法（传统视觉 / RKNN NPU 伪代码）

```cpp
// 传统 OpenCV 思路(划痕/污渍/缺口):
//   cvtColor -> threshold/adaptiveThreshold -> findContours
//   按轮廓面积/长宽比分类, 换算像素当量得到 mm 尺寸, 与设置页公差比较

// RK3568 NPU(RKNN) 思路:
//   rknn_init(&ctx, model_data, model_size, 0);          // 加载 .rknn 模型
//   rknn_inputs_set(ctx, 1, &input);                     // 相机帧
//   rknn_run(ctx, nullptr); rknn_outputs_get(...);       // 推理
//   解析输出框 -> DefectItem{kind, name, region} -> PartResult
//   单帧 640x640 检测在 RK3568 NPU 上一般 < 50ms
```

### 4.3 PLC / 剔除信号（libmodbus——已提供真实实现）

工程内 **`modbus_output.h/.cpp` 是 RTU 输出的真实实现**（默认不参与编译）：

```bash
sudo apt install -y libmodbus-dev
./build.sh with_modbus        # 推荐; 等价 qmake CONFIG+=with_modbus && make, 且自动清理旧目标
```

MainWindow 内接线（站号/线圈地址按现场 PLC 填写）：

```cpp
#include "modbus_output.h"
// 成员: ModbusOutput *m_plc = nullptr;
m_plc = new ModbusOutput("/dev/ttyS3", 9600, 1, 0x10, this);
// producePart 的 NG 分支: m_plc->writeCoil(true);   // 剔除信号
// OK 分支:                m_plc->writeCoil(false);  // 复位
```

连接断开时自动重建上下文重连一次; 响应超时 200ms, 不阻塞检测节拍。

### 4.4 MES / 上位机上报（mesclient——已提供实现，需开关启用）

```bash
sudo apt install -y libqt5network5      # 通常随 Qt5 已装
./build.sh with_mes                      # 等价 qmake CONFIG+=with_mes && make
```

在「参数设置 → 外设与集成」填 MES 地址并勾选启用即可，无需改代码。上报行为：

| 项目 | 说明 |
| --- | --- |
| 报文 | 逐件 `POST` JSON：时间/工位/编号/判定/缺陷/类别/实测·公称·公差/耗时；交班时另发一条 `{"type":"shift",...}` |
| 失败处理 | 进内存队列(上限 500)，30s 后自动重试；队列满丢最旧——**绝不阻塞检测节拍** |
| 发送策略 | 逐条串行(间隔 80ms)，避免与 PLC 共用网口时互相压垮 |
| 未编译时 | 退化为空实现，界面上提示一次，产线照常运行 |

> 断电不保留队列。若要求"MES 断了也不能丢数据"，应把队列落到 `jsonl` 并在启动时回灌
> ——这属于可靠投递需求，本版按"尽力上报"实现。

### 4.5 质量停机（SPC 判据，无需外部依赖）

在「参数设置 → 质量停机与追溯」配置，两项均为 0 时关闭：

1. **连续 NG 停机**（默认 5 件）：连续 N 件判定 NG 即停机待确认。
2. **班次良率下限**（默认关闭）：本班累计满 20 件后，良率低于下限即停机；满 20 件
   才判断是为了避免交接班开局几件不良造成误停。

触发后：停止检测 + 顶栏报警常亮 + 运行日志记一条「质量停机: 原因」+ 弹确认框。
操作员排除原因后点「启动检测」即恢复，连续 NG 计数与触发标志一并清零。
设计取向是"停机"而非"仅报警"——连续出不良时继续跑只会批量报废。

## 8. 架构与数据流

```
main.cpp (Fusion + 全局深色主题 + 小屏字号自适应)
   │
MainWindow ── 数据引擎: generatePart() [集成点:真实算法] ──▶ PartResult (partdata.h, 数据契约)
   │                                                              │
   ├─ InspectionView  ◀── showPart(): 扫描动画/缺陷标注/NG闪烁/回放 │
   ├─ 右侧面板        ◀── 当前判定(OK·NG/编号/缺陷/耗时)           │
   ├─ 检测记录表      ◀── appendRecord(): 全部/仅NG/仅OK筛选       │
   ├─ StatsPage      ◀── 维度化(小时/班次/周): 趋势/帕累托/明细/摘要 │
   ├─ EventLogWidget ◀── 启停/改参/NG/导出: 四级事件流(500 条)     │
   ├─ AlarmPage      ◀── 仅 NG: 入表/筛选/导出CSV(遵守筛选)        │
   ├─ SettingsPage ── applied() ──▶ 节拍/合格率/公差 (QSettings 持久化)
   └─ 导出通道       ◀── 日桶 DayStat ──▶ 周报/月报 CSV(7/30 天)
```

- **数据契约**: 界面只认 `PartResult`，算法侧(OpenCV/RKNN)只需填充该结构，界面零改动。
- **刷新路径**: 相机画面事件驱动(仅扫描动画期 ~60fps)；统计页 1Hz + 脏标记，且仅可见时刷新。
- **内存封顶**: 检测记录 200 / 报警 500 / 趋势 120 点 / 小时桶 24 / 班次桶 21 / 日桶 62 / 运行日志 500 / 回放缓存 200 / NG 图像 20 张(约 5MB)。

## 9. 目录结构

```
WorkpieceInspection/
├── WorkpieceInspection.pro   # qmake 工程文件(含可选依赖注释)
├── main.cpp                  # 入口 + Fusion 全局深色主题
├── mainwindow.h/.cpp         # 主框架: 顶栏/侧边导航/页面栈/数据引擎
├── inspectionview.h/.cpp     # 相机画面控件(扫描动画/缺陷标注/尺寸标尺)
├── chartwidgets.h/.cpp       # 帕累托图 + 趋势图(纯 QPainter, 不依赖 QtCharts)
├── statspage.h/.cpp          # 统计分析页
├── alarmpage.h/.cpp          # 报警记录页
├── settingspage.h/.cpp       # 参数设置页(QSettings 持久化)
├── eventlogwidget.h/.cpp     # 运行日志面板(四级事件/筛选/导出)
├── reportgenerator.h/.cpp    # DayStat/ShiftStat + 班次·周·日报表生成
├── nggallerywidget.h/.cpp    # NG 图像墙(20 张缩略图, 双击放大)
├── mesclient.h/.cpp          # MES 上报(JSON/内存队列/可选网络)
├── csvutil.h/.cpp            # CSV 写入底层(BOM/转义/默认下载目录)
└── partdata.h                # 检测结果数据结构(算法对接的数据契约)
```

## 10. 性能设计说明

- 相机画面仅在扫描动画期间以 ~60fps 重绘（每个工件约 0.4s），扫描结束即停止；
  时间戳刷新为 1Hz，待机时无连续重绘。
- 统计页图表 **仅在页面可见且数据变化时** 以 ≤1Hz 刷新（脏标记 + 节流）。
- 检测记录表上限 200 行、报警表上限 500 行、趋势图上限 120 点，内存恒定。
- **报警持久化**: 每条 NG 追加写入
  `~/.local/share/ZTL/WorkpieceInspection/alarms.jsonl`(JSONL, 超 1MB 轮转 .old),
  重启自动恢复最近 500 条; **统计快照**(总数/OK/NG/缺陷计数/小时桶/工件编号)
  经 QSettings 持久化, 断电重启后续算, 仅「复位统计」清零。
  全部界面使用样式表一次着色，运行期无 QSS 反复解析；图表/画面均为轻量 QPainter 绘制。
- **紧凑布局**: 屏高 ≤620px 时自动启用——统计六宫格移至底排(260px)、
  右栏收窄至 220px、记录表短表头、判定牌 30pt、相机最小 360×220。
  1024×600 目标屏纵向预算约 472px < 504px 可用(留 32px 余量);
  所有 UI 尺寸预算均按"最小实际部件尺寸"核算, 而非设计稿尺寸。
- 数据结构与页面解耦（`PartResult`），接入真实算法时界面代码零改动。
- **V1.5 追加的性能措施**（均为"不在热路径上花钱"的思路）：
  1. **持久化节流**：统计快照从"每件写一次 QSettings"改为 5 秒聚合 + 退出补写，
     40 件/分时 ini 写入频次由 0.67 次/秒降至约 0.2 次/秒（降幅约 97%）。
  2. **样式只改一次**：状态灯颜色、判定牌状态、良率阈值均做缓存，值未变化便不
     调 `setStyleSheet`——QSS 重解析是每次检测都会付的固定成本。
  3. **批量插入**：记录表与运行日志插入期间 `setUpdatesEnabled(false)`，把 6 次
     单元格写入合并为一次重绘。
  4. **局部重绘**：相机画面 1Hz 时间戳改为 `update(时间戳矩形)`，重绘面积由整幅
     降至约 8%，待机时尤其明显。
  5. **QSS 精简**：移除 `* { outline: none; }` 全局通配选择器，改为枚举可聚焦控件，
     避免每个控件都参与一次通配匹配。
  6. **表格固定行高**：`setWordWrap(false)` + 固定 `defaultSectionSize`，省去每行
     文本换行测量。

## 11. 常见问题

- **重复启动被拒** → 程序自带单实例保护(QLockFile), 第二个实例静默退出; 异常断电后残留锁文件会经 PID 检查自动判定失效, 无需手工清理。
- **屏幕自动变黑** → 10 分钟无触摸/按键触发防烧屏息屏, 触摸屏幕即恢复(首次触摸只唤醒, 不会误触控件)。
- **运行日志** → `~/WorkpieceInspection.log`(含 Qt 警告与错误, 超 1MB 轮转为 `.old`), 现场排查先看这里。

- **中文显示为方块** → `sudo apt install fonts-wqy-zenhei` 后重启程序。
- **make 提示找不到 qmake/mkspecs** → `sudo apt install qtbase5-dev qtbase5-dev-tools`。
- **屏幕方向不对** → linuxfb 下加 `QT_QPA_PLATFORM=linuxfb:fb=/dev/fb0:rotation=90`。
- **触摸不准** → eglfs 使用 tslib: `QT_QPA_EGLFS_INTEGRATION=eglfs_kms` 并校准触屏。

## 12. 功能边界与已知限制

- **数据为模拟生成**: 工件、缺陷、尺寸、节拍均由 `generatePart()` 按设置页参数模拟; 接入真实相机/算法后由硬件数据取代(见第 4 节集成点)。
- **单相机演示**: 界面按 CAM-01 单工位设计; 多工位需扩展 `PartResult` 携带工位号并复制画面区。
- **无用户权限体系**: 如需操作员/工程师分级(改参数需登录), 需另加登录页与权限校验, 本版未包含。
- **无 MES/上位机上传**: 报警已本地持久化(`alarms.jsonl`, 断电保留最近 1MB), 检测结果 CSV 导出; 对接 MES 需经第 4 节 PLC/通讯集成点由集成方实现。
- **小时良率图首桶为"进行中"**: 当前小时的良率随检测实时变化, 属预期行为。
- **纯触摸工位无右键菜单**: Widgets 触摸栈(linuxfb/eglfs)不把长按合成
  右键, 双击回放为主路径, "复制工件编号"需鼠标; 若需触摸复制,
  应加行内按钮而非模拟手势。
- **相机模式下的回放**: 历史检测帧不持久化(内存/磁盘代价过高), 回放时
  底图为当前实时帧并叠加暗幕与「回放」角标, 缺陷标注位置仅供参考;
  演示模式(无相机)的回放与原始画面完全一致。
- **中文字体依赖**: 板上无中文字体时界面显示方块, 需安装 `fonts-wqy-zenhei`(见第 1 节)。
