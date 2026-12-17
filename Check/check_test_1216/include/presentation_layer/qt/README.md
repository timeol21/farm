# presentation_layer/qt —— 本地 Qt 页面（预留）

## 定位

Qt 页面与 `protocol/northbound` 是**同一层的两种并行实现方式**：

| 通道 | 面向对象 | 方向 |
| --- | --- | --- |
| `protocol/northbound`（Web / MQTT / TCP） | 上位机、MES、远程客户端 | 网络收发 |
| `qt`（本目录） | 现场操作员、本地屏幕 | 本地 UI |

两者都只做一件事：把外部输入翻译成 `BusinessMessage` 交给 `HallService`，
以及把业务结果渲染/回传；**均不得包含业务判断**。

## 依赖约束

- 允许：`qt` → `business_layer`（经 `HallService`）
- 禁止：`qt` → `data_layer`（不得绕过业务层直接操作设备）
- 禁止：任何层 → `qt`（Qt 是叶子节点，只被 `PresentationLayer` 装配）

## 接入方式（待实现）

1. 把 `check_qt` / 本机 `QT/WorkpieceInspection` 的页面代码迁入本目录；
2. 提供 `QtChannel` 类，接口对齐 `PresentationLayer::init/start/stop`；
3. 在 `PresentationLayer` 内增加一个 `qtChannel_` 成员，与 `webServer_` 并列启停；
4. Qt 事件循环阻塞问题：`QtChannel::start()` 需在独立线程或由 `PresentationLayer::run()`
   的阻塞段驱动，不得阻塞 `main` 之前的初始化链。

## 当前状态

空目录占位。QML / Widgets 选型、页面清单待与现有 Qt 实现对齐后确定。
