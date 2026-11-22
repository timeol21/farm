#pragma once

namespace cfg {
class ConfigManager;
}

// =============================================================================
// 日志栈启动
//
// 队列 / sink / 级别 / 注册 / 配置 dump 全在这里, 装配点只需要一行。
// 顺序不可换: dumpToLog 必须在 registerLogger 之后, 否则这次 dump 会被丢掉。
// =============================================================================
class LogSystem {
public:
    // 配置加载完之后、第一条 LOG_* 之前调用一次; 起不来抛 runtime_error
    static void install(const cfg::ConfigManager& config);
};
