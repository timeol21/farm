#ifndef CHECK_COMMON_GUARD_H
#define CHECK_COMMON_GUARD_H

#include <atomic>
#include <string>
#include <thread>

namespace check
{

class Config;

/*
    基础设施 · 运行保护（Guard）

    解决两个问题：
      1) 崩溃不可追溯：进程被内核杀/段错误时，日志往往来不及落盘。
         本模块安装致命信号兜底，只用异步信号安全的系统调用写
         third_party/runtime/crash_<时间>_<pid>.txt，同时落下 third_party/runtime/PAUSED 标记，
         下次启动默认拒绝运行，避免"带病重启"反复触发同一故障。
      2) 资源耗尽后继续跑：按 system.json 的 resource 段周期检查
         进程内存 / 系统内存 / 磁盘余量 / CPU 温度，越限即转入暂停态，
         由主循环优雅停机，绝不"越限后继续拍照写盘"。

    暂停语义（重要）：
      暂停 = 停止接受新任务 + 优雅停机 + 留下 PAUSED 标记 + 由人确认后
      带 --resume 才能再启动。任何情况下都不做自动重启，避免掩盖故障。

    约束：
      - common 层内部模块，不反向依赖任何层
      - 信号处理路径内禁止日志、禁止分配内存、禁止加锁
*/
class Guard
{
public:
    static Guard& instance();

    // 安装致命信号兜底；只做一次，可在配置加载前调用（不依赖 Config）
    static void installSignalHandlers();

    // 依据 system.json 的 resource 段启动资源监测线程；返回 false 表示配置不全但已降级运行
    bool start(const Config& system);
    void stop();

    // 是否已进入暂停态（主循环据此退出）
    bool paused() const { return paused_.load(); }

    // 请求暂停：记录首个原因、落 PAUSED 标记、打印日志；重复调用只记第一次
    void requestPause(const std::string& reason);

    // 暂停原因（首个）
    std::string pauseReason() const;

    /*
        暂停标记（跨进程）：
          third_party/runtime/PAUSED 存在即视为"上次异常收尾，未获人工确认"，
          启动时默认拒绝运行；--resume 才会清除。
    */
    static bool        hasPauseMarker();
    static std::string pauseMarkerReason();
    static bool        clearPauseMarker();
    static std::string runtimeDir();

    /*
        资源检查（只读，不启动任何线程）：
          evaluate() 返回空串表示全部正常，否则返回越限原因。
          snapshot() 返回人类可读的一行状态，供预检与健康日志使用。
        两者均被 preflight 复用，因此不依赖 Guard 实例状态。
    */
    static std::string evaluate(const Config& system);
    static std::string snapshot(const Config& system);

    // 采集单项指标；失败返回负数
    static long processRssMb();
    static int  systemMemUsedPercent();
    static long diskFreeMb(const std::string& absPath);
    static int  maxCpuTempCelsius();

private:
    Guard() = default;
    Guard(const Guard&)            = delete;
    Guard& operator=(const Guard&) = delete;

    void loop();

    std::thread       thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
    std::string       reason_;
    int               intervalMs_ = 5000;
    const Config*     config_     = nullptr; // 指向 ConfigManager 持有的 system 段，生命周期长于本对象
};

} // namespace check

#endif // CHECK_COMMON_GUARD_H
