#include "common/log/log_system.h"

#include "common/config/config_manager.h"
#include "common/log/log.h"
#include "common/log/log_manager.h"
#include "common/log/log_queue.h"
#include "common/log/log_sink.h"

#include <memory>
#include <stdexcept>
#include <string>

namespace {

LogLevel toLevel(const std::string& name) {
    if (name == "debug") return LogLevel::DEBUG;
    if (name == "warning" || name == "warn") return LogLevel::WARNING;
    if (name == "error") return LogLevel::ERROR;
    return LogLevel::INFO;
}

}  // namespace

void LogSystem::install(const cfg::ConfigManager& config) {
    auto queue = std::make_shared<BlockingQueue>();
    auto logger = std::make_shared<AsyncLogger>(queue);
    logger->addSink(std::make_shared<FileSink>(config.logDir()));  // 日志目录由 FileSink 自己建
    logger->addSink(std::make_shared<ConsoleSink>());              // 现场调试: LOG_* 同时打到终端
    // DEBUG 里全是心跳, 落盘会刷屏; 排查时把 box.logLevel 改 "debug" 重启
    logger->setLogLevel(toLevel(config.logLevel()));
    if (!logger->start()) {
        throw std::runtime_error(">>> 错误：日志系统启动失败");
    }

    LoggerManager::instance().registerLogger("work", logger);
    config.dumpToLog();
}
