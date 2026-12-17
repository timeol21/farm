#include "common/log/logger.h"

#include <cstdarg>
#include <cstring>
#include <ctime>
#include <mutex>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

namespace check
{

namespace
{
// 批量并行识别时多个 worker 会同时写日志，锁保证一行不被打断、文件/控制台顺序一致
std::mutex g_logWriteMutex;
}

Logger& Logger::instance()
{
    static Logger logger;
    return logger;
}

LogLevel Logger::parseLevel(const std::string& name)
{
    if (name == "debug") return LogLevel::DEBUG;
    if (name == "warn")  return LogLevel::WARN;
    if (name == "error") return LogLevel::ERROR;
    return LogLevel::INFO;
}

const char* Logger::tag(LogLevel level)
{
    static const char* tags[] = {"[DEBUG]", "[INFO ]", "[WARN ]", "[ERROR]"};
    return tags[(int)level];
}

const char* Logger::baseName(const char* file)
{
    const char* p = strrchr(file, '/');
    return p ? (p + 1) : file;
}

bool Logger::init(const std::string& level, const std::string& logDir)
{
    level_ = parseLevel(level);

    ::mkdir(logDir.c_str(), 0755);

    std::string path = logDir + "/check_test.log";
    FILE*       fp   = ::fopen(path.c_str(), "a");
    if (fp == nullptr)
    {
        // 目录不可写时退化为纯控制台输出，不影响系统启动
        file_ = nullptr;
        return false;
    }

    file_    = fp;
    logPath_ = path;
    return true;
}

void Logger::shutdown()
{
    if (file_ != nullptr)
    {
        ::fclose(file_);
        file_ = nullptr;
    }
}

void Logger::write(LogLevel level, const char* file, int line, const char* fmt, ...)
{
    if ((int)level < (int)level_)
    {
        return;
    }

    std::lock_guard<std::mutex> lock(g_logWriteMutex);

    struct timeval tv;
    struct tm      tmNow;
    ::gettimeofday(&tv, nullptr);
    ::localtime_r(&tv.tv_sec, &tmNow);

    char stamp[32] = {0};
    ::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tmNow);

    char body[1024] = {0};
    va_list args;
    va_start(args, fmt);
    ::vsnprintf(body, sizeof(body), fmt, args);
    va_end(args);

    std::string message;
    {
        char head[2048] = {0};
        ::snprintf(head, sizeof(head), "%s.%03d %s [%s:%d] %s",
                   stamp, (int)(tv.tv_usec / 1000), tag(level),
                   baseName(file), line, body);
        message = head;
    }

    ::fprintf(stdout, "%s\n", message.c_str());
    ::fflush(stdout);

    if (file_ != nullptr)
    {
        ::fprintf(file_, "%s\n", message.c_str());
        ::fflush(file_);
    }
}

} // namespace check
