#pragma once
#include "common/config/config_object.h"

#include <string>
#include <vector>

// =============================================================================
// 配置切片(Config Slice)
//
// 问题:改动前 ConfigManager 是个"谁都能伸手抓一把"的全局池,53 处
//       ConfigManager::instance() 散在 13 个文件的方法体深处,构造函数签名
//       完全看不出这个类依赖配置。
//
// 做法:按"消费者"把整份配置切成 8 张只读卡片,在装配点(app_main)取一次,
//       按构造参数发给唯一的使用者。业务类内部不再出现 ConfigManager。
//
// 三条设计约束(别改成更"漂亮"的样子):
//   1. 这里只放 POD,不放逻辑、不放指针、不 include 任何业务层类型。
//   2. 按值传、按值存。不做"只读视图 + 引用成员"——那会引入生命期陷阱
//      (改动前的 WashCarStateMachine::pointTable_ 就是这么埋的雷)。
//   3. 每张卡只装该消费者要用的字段。卡的"缺失"本身就是信息:拿不到的字段
//      就不可能误用。
//
// 关于时效性:配置在运行期不会变。ConfigManager 的 root_/activeMachine_ 只在
// load() 里赋值;配置台保存(savePatch/rollback)只改 m_raw 并立即重启进程。
// 所以"构造时快照"与"每次现读"结果恒等,不是妥协。
// =============================================================================

namespace cfg {

// 大厅服务:只管"多久跑一次"和"要轮询哪几个 AI 区域"
struct LobbySettings {
    TimingConfig                 timing;
    int                          aiDetectionIntervalMs = 2000;  // 原 ai().workingIntervalMs
    std::vector<AiRegionBinding> aiRegions;                     // 原 ai().regions
};

// 命令服务 + 命令对象:报文怎么反查、点在哪
struct CommandSettings {
    std::string       boxNo;
    std::string       plcId;      // 已解析好,见 ConfigManager::resolvePlcId()
    MqttTopicsConfig  topics;
    MachinePointTable machine;
};

// MQTT 传输:连谁、怎么重连(顺带把原来 5 个散参数并成 1 个)
struct MqttSettings {
    std::string      brokerIp;
    short            port = 1883;
    std::string      username;
    std::string      password;
    std::string      boxNo;
    MqttTopicsConfig topics;
    int              heartbeatSec = 30;
    int              reconnectBaseSec = 2;
    int              reconnectMaxRetry = 5;
};

// 洗车服务 + 状态机:这台机器是谁、点位表长什么样、守卫开多严
struct WashCarSettings {
    std::string         machineType;   // "haiTian" / "yiGongLi",取自已选中的点位表
    std::string         machineLabel;  // "HaiTian" / "YiGongLi",日志用
    std::string         boxNo;
    std::string         storageRoot;   // maintenance.flag 落盘目录
    TimingConfig        timing;
    StateMachineConfig  stateMachine;
    MachinePointTable   pointTable;    // 按值,状态机再拷一份,谁都不持有全局引用
};

// AI 检测
struct DetectionSettings {
    AiConfig    ai;
    std::string alarmImageDir;
};

// 本地配置台账号
struct AuthSettings {
    AdminConfig admin;
};

// 设备服务:目前只有"PLC 关没关"这一个开关,留着随采集参数增长
struct DeviceSettings {
    bool plcEnabled = true;
};

// 表现层拼响应要用的业务标识
struct HttpSettings {
    std::string boxNo;
    std::string plcId;
};

}  // namespace cfg
