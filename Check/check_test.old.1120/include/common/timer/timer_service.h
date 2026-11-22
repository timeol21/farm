#ifndef CHECK_COMMON_TIMER_SERVICE_H
#define CHECK_COMMON_TIMER_SERVICE_H

#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>

namespace check
{

/*
    定时器类（基础设施）
    职责：全系统周期任务（定时巡检、定时上报、定时业务触发）。
    实现：单线程 + 条件变量，按毫秒周期调度；任务体在下层（业务层）注册。
*/
class TimerService
{
public:
    typedef std::function<void()> Task;

    TimerService() = default;
    ~TimerService();

    // intervalMs 周期；immediate=true 时注册后立即执行一次
    bool addPeriodic(const std::string& name, unsigned intervalMs,
                     Task task, bool immediate = false);
    bool remove(const std::string& name);

    void start();
    void stop();
    bool running() const { return running_; }

private:
    struct Entry
    {
        unsigned intervalMs    = 1000;
        uint64_t nextDueMs     = 0;
        Task     task;
    };

    void loop();

    mutable std::mutex      mutex_;
    std::condition_variable cond_;
    std::map<std::string, Entry> entries_;
    std::thread             worker_;
    bool                    running_ = false;
    bool                    quit_    = false;
};

} // namespace check

#endif // CHECK_COMMON_TIMER_SERVICE_H
