#ifndef CHECK_COMMON_LOGGER_H
#define CHECK_COMMON_LOGGER_H

#include <cstdio>
#include <string>

namespace check
{

enum class LogLevel
{
    DEBUG = 0,
    INFO,
    WARN,
    ERROR
};

/*
    日志类（基础设施）
    职责：分级输出、按大小滚动、归档。
    当前阶段：控制台 + 单文件输出；滚动/压缩为 TODO。
*/
class Logger
{
public:
    static Logger& instance();

    // level: debug/info/warn/error
    bool init(const std::string& level, const std::string& logDir = "./log");
    void shutdown();

    void setTimeoutSeconds(int sec) { timeoutSeconds_ = sec; }

    void write(LogLevel level, const char* file, int line, const char* fmt, ...);

    LogLevel level() const { return level_; }

private:
    Logger() = default;
    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    static LogLevel         parseLevel(const std::string& name);
    static const char*      tag(LogLevel level);
    static const char*      baseName(const char* file);

    LogLevel    level_          = LogLevel::INFO;
    int         timeoutSeconds_ = 3;
    FILE*       file_           = nullptr;
    std::string logPath_;
};

} // namespace check

#define LOG_DEBUG(...) ::check::Logger::instance().write(::check::LogLevel::DEBUG, __FILE__, __LINE__, __VA_ARGS__)
#define LOG_INFO(...)  ::check::Logger::instance().write(::check::LogLevel::INFO,  __FILE__, __LINE__, __VA_ARGS__)
#define LOG_WARN(...)  ::check::Logger::instance().write(::check::LogLevel::WARN,  __FILE__, __LINE__, __VA_ARGS__)
#define LOG_ERROR(...) ::check::Logger::instance().write(::check::LogLevel::ERROR, __FILE__, __LINE__, __VA_ARGS__)

#endif // CHECK_COMMON_LOGGER_H
