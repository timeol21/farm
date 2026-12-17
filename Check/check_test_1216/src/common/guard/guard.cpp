#include "common/guard/guard.h"

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <chrono>
#include <vector>

#include "common/config/config.h"
#include "common/log/logger.h"
#include "common/paths/paths.h"

namespace check
{

namespace
{

/*
    信号处理路径专用状态：
    必须是静态定长缓冲 + 预计算路径，处理函数内不得分配内存、不得加锁。
*/
char g_runtimeDir[512] = {0};
char g_crashDir[512]   = {0};
char g_pausedPath[512] = {0};
volatile sig_atomic_t g_inHandler = 0;

// 异步信号安全：把非负整数写入 buf，返回写入长度
size_t safeUtoa(unsigned long v, char* buf, size_t cap)
{
    char tmp[24];
    size_t n = 0;
    do
    {
        tmp[n++] = (char)('0' + (int)(v % 10UL));
        v /= 10UL;
    } while (v != 0UL && n < sizeof(tmp));

    if (n >= cap)
    {
        n = cap - 1;
    }
    for (size_t i = 0; i < n; ++i)
    {
        buf[i] = tmp[n - 1 - i];
    }
    return n;
}

size_t safeStrlen(const char* s)
{
    size_t n = 0;
    while (s[n] != '\0')
    {
        ++n;
    }
    return n;
}

void safeWrite(int fd, const char* s)
{
    if (fd < 0 || s == nullptr)
    {
        return;
    }
    const size_t total = safeStrlen(s);
    size_t off = 0;
    while (off < total)
    {
        const ssize_t n = ::write(fd, s + off, total - off);
        if (n <= 0)
        {
            break;
        }
        off += (size_t)n;
    }
}

const char* signalName(int sig)
{
    switch (sig)
    {
    case SIGSEGV: return "SIGSEGV(段错误/非法访存)";
    case SIGABRT: return "SIGABRT(abort)";
    case SIGBUS:  return "SIGBUS(总线错误)";
    case SIGFPE:  return "SIGFPE(算术异常)";
    case SIGILL:  return "SIGILL(非法指令)";
    case SIGSYS:  return "SIGSYS(非法系统调用)";
    default:      return "UNKNOWN";
    }
}

/*
    致命信号处理：写崩溃报告 + 落 PAUSED 标记 + _exit。
    绝不返回原执行流（信号可能反复触发），也不尝试恢复。
*/
void onFatalSignal(int sig, siginfo_t* info, void* /*uctx*/)
{
    if (g_inHandler != 0)
    {
        ::_exit(128 + sig);
    }
    g_inHandler = 1;

    const time_t now = ::time(nullptr);

    // 崩溃报告：runtime/crash_<epoch>_<pid>.txt
    char path[640];
    size_t n = 0;
    const char* prefix = g_crashDir[0] != '\0' ? g_crashDir : "/tmp";
    const size_t plen = safeStrlen(prefix);
    for (size_t i = 0; i < plen && n < sizeof(path) - 1; ++i)
    {
        path[n++] = prefix[i];
    }
    const char* tail = "/crash_";
    for (size_t i = 0; tail[i] != '\0' && n < sizeof(path) - 1; ++i)
    {
        path[n++] = tail[i];
    }
    n += safeUtoa((unsigned long)now, path + n, sizeof(path) - n - 1);
    path[n++] = '_';
    n += safeUtoa((unsigned long)::getpid(), path + n, sizeof(path) - n - 1);
    const char* ext = ".txt";
    for (size_t i = 0; ext[i] != '\0' && n < sizeof(path) - 1; ++i)
    {
        path[n++] = ext[i];
    }
    path[n] = '\0';

    const int fd = ::open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    safeWrite(fd, "signal=");
    safeWrite(fd, signalName(sig));
    safeWrite(fd, "\n");
    if (info != nullptr)
    {
        safeWrite(fd, "fault_addr=0x");
        char hex[24];
        size_t hn = 0;
        unsigned long addr = (unsigned long)info->si_addr;
        if (addr == 0UL)
        {
            hex[hn++] = '0';
        }
        while (addr != 0UL && hn < sizeof(hex))
        {
            const unsigned long d = addr & 0xFUL;
            hex[hn++] = (char)(d < 10UL ? ('0' + (int)d) : ('a' + (int)(d - 10UL)));
            addr >>= 4;
        }
        while (hn > 0)
        {
            const char c = hex[--hn];
            if (::write(fd, &c, 1) != 1)
            {
                break;
            }
        }
        safeWrite(fd, "\n");
    }
    safeWrite(fd, "epoch=");
    char num[24];
    const size_t sn = safeUtoa((unsigned long)now, num, sizeof(num));
    if (::write(fd, num, sn) != (ssize_t)sn) { /* ignore */ }
    safeWrite(fd, "\npid=");
    const size_t pn = safeUtoa((unsigned long)::getpid(), num, sizeof(num));
    if (::write(fd, num, pn) != (ssize_t)pn) { /* ignore */ }
    safeWrite(fd, "\nnote=进程被致命信号终止，已自动转入暂停态，需人工确认后 --resume 再启动\n");
    if (fd >= 0)
    {
        ::close(fd);
    }

    // PAUSED 标记：下次启动默认拒绝运行
    if (g_pausedPath[0] != '\0')
    {
        const int pf = ::open(g_pausedPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (pf >= 0)
        {
            safeWrite(pf, "reason=fatal_signal: ");
            safeWrite(pf, signalName(sig));
            safeWrite(pf, "\ntime=");
            const size_t tn = safeUtoa((unsigned long)now, num, sizeof(num));
            if (::write(pf, num, tn) != (ssize_t)tn) { /* ignore */ }
            safeWrite(pf, "\ncrash_report=");
            safeWrite(pf, path);
            safeWrite(pf, "\n");
            ::close(pf);
        }
    }

    ::_exit(128 + sig);
}

bool readFileFirstLine(const char* path, char* buf, size_t cap)
{
    const int fd = ::open(path, O_RDONLY);
    if (fd < 0)
    {
        return false;
    }
    const ssize_t n = ::read(fd, buf, cap - 1);
    ::close(fd);
    if (n <= 0)
    {
        return false;
    }
    buf[n] = '\0';
    return true;
}

void ensureDir(const std::string& path)
{
    if (!path.empty())
    {
        Paths::makeDirs(path);
    }
}

std::string pausedText(const std::string& reason)
{
    char buf[128];
    const time_t now = ::time(nullptr);
    struct tm tmv;
    ::localtime_r(&now, &tmv);
    ::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
               tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
               tmv.tm_hour, tmv.tm_min, tmv.tm_sec);

    std::string text;
    text += "reason=";
    text += reason;
    text += "\ntime=";
    text += buf;
    return text;
}

} // namespace

Guard& Guard::instance()
{
    static Guard guard;
    return guard;
}

std::string Guard::runtimeDir()
{
    return Paths::resolve("third_party/runtime");
}

void Guard::installSignalHandlers()
{
    const std::string runtime = runtimeDir();
    ensureDir(runtime);

    ::snprintf(g_runtimeDir, sizeof(g_runtimeDir), "%s", runtime.c_str());
    ::snprintf(g_crashDir, sizeof(g_crashDir), "%s", runtime.c_str());
    ::snprintf(g_pausedPath, sizeof(g_pausedPath), "%s/PAUSED", runtime.c_str());

    ensureDir(runtime + "/crash");

    struct sigaction sa;
    ::memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = onFatalSignal;
    sa.sa_flags     = SA_SIGINFO | SA_RESETHAND;
    ::sigemptyset(&sa.sa_mask);

    const int sigs[] = {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL, SIGSYS};
    for (size_t i = 0; i < sizeof(sigs) / sizeof(sigs[0]); ++i)
    {
        ::sigaction(sigs[i], &sa, nullptr);
    }
}

bool Guard::hasPauseMarker()
{
    struct stat st;
    return ::stat((runtimeDir() + "/PAUSED").c_str(), &st) == 0;
}

std::string Guard::pauseMarkerReason()
{
    const std::string path = runtimeDir() + "/PAUSED";
    FILE* fp = ::fopen(path.c_str(), "r");
    if (fp == nullptr)
    {
        return std::string();
    }

    std::string text;
    char line[256];
    while (::fgets(line, sizeof(line), fp) != nullptr)
    {
        text += line;
        if (text.size() > 1024)
        {
            break;
        }
    }
    ::fclose(fp);
    return text;
}

bool Guard::clearPauseMarker()
{
    return ::unlink((runtimeDir() + "/PAUSED").c_str()) == 0;
}

long Guard::processRssMb()
{
    FILE* fp = ::fopen("/proc/self/status", "r");
    if (fp == nullptr)
    {
        return -1;
    }
    long kb   = -1;
    char line[256];
    while (::fgets(line, sizeof(line), fp) != nullptr)
    {
        if (::strncmp(line, "VmRSS:", 6) == 0)
        {
            kb = ::atol(line + 6);
            break;
        }
    }
    ::fclose(fp);
    return kb < 0 ? -1 : kb / 1024;
}

int Guard::systemMemUsedPercent()
{
    FILE* fp = ::fopen("/proc/meminfo", "r");
    if (fp == nullptr)
    {
        return -1;
    }
    long total = -1;
    long avail = -1;
    char line[256];
    while (::fgets(line, sizeof(line), fp) != nullptr)
    {
        if (total < 0 && ::strncmp(line, "MemTotal:", 9) == 0)
        {
            total = ::atol(line + 9);
        }
        else if (avail < 0 && ::strncmp(line, "MemAvailable:", 13) == 0)
        {
            avail = ::atol(line + 13);
        }
        if (total > 0 && avail > 0)
        {
            break;
        }
    }
    ::fclose(fp);

    if (total <= 0 || avail < 0)
    {
        return -1;
    }
    return (int)((total - avail) * 100 / total);
}

long Guard::diskFreeMb(const std::string& absPath)
{
    struct statvfs vfs;
    if (::statvfs(absPath.c_str(), &vfs) != 0)
    {
        return -1;
    }
    const unsigned long long freeBytes =
        (unsigned long long)vfs.f_bavail * (unsigned long long)vfs.f_frsize;
    return (long)(freeBytes / (1024ULL * 1024ULL));
}

int Guard::maxCpuTempCelsius()
{
    const char* base = "/sys/class/thermal";
    DIR* dir = ::opendir(base);
    if (dir == nullptr)
    {
        return -1;
    }

    int maxMilli = -1;
    struct dirent* entry = nullptr;
    while ((entry = ::readdir(dir)) != nullptr)
    {
        if (::strncmp(entry->d_name, "thermal_zone", 12) != 0)
        {
            continue;
        }
        char path[320];
        ::snprintf(path, sizeof(path), "%s/%s/temp", base, entry->d_name);
        char buf[64];
        if (!readFileFirstLine(path, buf, sizeof(buf)))
        {
            continue;
        }
        const int milli = ::atoi(buf);
        if (milli > maxMilli)
        {
            maxMilli = milli;
        }
    }
    ::closedir(dir);

    return maxMilli < 0 ? -1 : maxMilli / 1000;
}

std::string Guard::evaluate(const Config& system)
{
    if (!system.loaded())
    {
        return std::string();
    }

    // 进程自身内存
    const int watchProcessMb = system.getInt("resource.memory.watch_process_mb", 0);
    if (watchProcessMb > 0)
    {
        const long rss = processRssMb();
        if (rss > 0 && rss > (long)watchProcessMb)
        {
            char buf[128];
            ::snprintf(buf, sizeof(buf), "进程内存 %ldMB 超过阈值 %dMB", rss, watchProcessMb);
            return std::string(buf);
        }
    }

    // 系统可用内存
    const int memLimit = system.getInt("resource.memory.limit_percent", 0);
    if (memLimit > 0)
    {
        const int used = systemMemUsedPercent();
        if (used >= 0 && used >= memLimit)
        {
            char buf[128];
            ::snprintf(buf, sizeof(buf), "系统内存占用 %d%% 达到阈值 %d%%", used, memLimit);
            return std::string(buf);
        }
    }

    // 磁盘（取 watch_paths 中第一个路径代表分区）
    const int minFreeMb = system.getInt("resource.disk.min_free_mb", 0);
    if (minFreeMb > 0 && system.has("resource.disk.watch_paths"))
    {
        const nlohmann::json& paths = system.raw()["resource"]["disk"]["watch_paths"];
        if (paths.is_array() && !paths.empty() && paths[0].is_string())
        {
            const std::string abs = Paths::resolve(paths[0].get<std::string>());
            const long freeMb = diskFreeMb(abs);
            if (freeMb >= 0 && freeMb < (long)minFreeMb)
            {
                char buf[160];
                ::snprintf(buf, sizeof(buf), "磁盘剩余 %ldMB 低于阈值 %dMB（%s）",
                           freeMb, minFreeMb, abs.c_str());
                return std::string(buf);
            }
        }
    }

    // CPU 温度
    const int tempLimit = system.getInt("resource.temperature.limit_celsius", 0);
    if (tempLimit > 0)
    {
        const int temp = maxCpuTempCelsius();
        if (temp > 0 && temp >= tempLimit)
        {
            char buf[128];
            ::snprintf(buf, sizeof(buf), "CPU 温度 %d℃ 达到阈值 %d℃", temp, tempLimit);
            return std::string(buf);
        }
    }

    return std::string();
}

std::string Guard::snapshot(const Config& system)
{
    const long rss      = processRssMb();
    const int  memUsed  = systemMemUsedPercent();
    const int  temp     = maxCpuTempCelsius();
    const int  minFree  = system.getInt("resource.disk.min_free_mb", 0);

    std::string diskPath = ".";
    if (system.has("resource.disk.watch_paths"))
    {
        const nlohmann::json& paths = system.raw()["resource"]["disk"]["watch_paths"];
        if (paths.is_array() && !paths.empty() && paths[0].is_string())
        {
            diskPath = Paths::resolve(paths[0].get<std::string>());
        }
    }
    const long freeMb = diskFreeMb(diskPath);

    char buf[512];
    ::snprintf(buf, sizeof(buf),
               "进程内存=%ldMB 系统内存=%d%% 磁盘剩余=%ldMB(阈值%dMB) CPU温度=%d℃",
               rss, memUsed, freeMb, minFree, temp);
    return std::string(buf);
}

bool Guard::start(const Config& system)
{
    if (running_.load())
    {
        return true;
    }

    installSignalHandlers();

    config_     = &system;
    intervalMs_ = system.getInt("resource.check_interval_ms", 5000);
    if (intervalMs_ < 500)
    {
        intervalMs_ = 500;
    }

    running_.store(true);
    thread_ = std::thread(&Guard::loop, this);
    LOG_INFO("保护机制已启动：检查周期 %dms，暂停标记 %s",
             intervalMs_, (runtimeDir() + "/PAUSED").c_str());
    return true;
}

void Guard::stop()
{
    if (!running_.exchange(false))
    {
        return;
    }
    if (thread_.joinable())
    {
        thread_.join();
    }
    LOG_INFO("保护机制已停止");
}

void Guard::requestPause(const std::string& reason)
{
    bool expected = false;
    if (!paused_.compare_exchange_strong(expected, true))
    {
        return; // 只记录第一个原因
    }

    reason_ = reason;

    const std::string runtime = runtimeDir();
    ensureDir(runtime);

    const std::string path = runtime + "/PAUSED";
    FILE* fp = ::fopen(path.c_str(), "w");
    if (fp != nullptr)
    {
        const std::string text = pausedText(reason);
        ::fwrite(text.c_str(), 1, text.size(), fp);
        ::fclose(fp);
    }

    LOG_ERROR("==== 触发保护暂停 ====");
    LOG_ERROR("原因: %s", reason.c_str());
    LOG_ERROR("已写入暂停标记: %s", path.c_str());
    LOG_ERROR("请人工确认故障后，删除该标记或用 --resume 启动");
    LOG_ERROR("======================");
}

std::string Guard::pauseReason() const
{
    return reason_;
}

void Guard::loop()
{
    while (running_.load())
    {
        for (int waited = 0; waited < intervalMs_ && running_.load(); waited += 100)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (!running_.load())
        {
            break;
        }

        const std::string reason = (config_ != nullptr) ? evaluate(*config_) : std::string();
        if (!reason.empty())
        {
            requestPause(reason);
            break;
        }
    }
}

} // namespace check
