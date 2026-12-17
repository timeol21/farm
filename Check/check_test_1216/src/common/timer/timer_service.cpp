#include "common/timer/timer_service.h"

#include <chrono>
#include <vector>

#include "common/log/logger.h"
#include "common/types.h"

namespace check
{

TimerService::~TimerService()
{
    stop();
}

bool TimerService::addPeriodic(const std::string& name, unsigned intervalMs,
                               Task task, bool immediate)
{
    if (name.empty() || intervalMs == 0 || !task)
    {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);

        Entry entry;
        entry.intervalMs = intervalMs;
        entry.nextDueMs  = nowMs() + (immediate ? 0 : intervalMs);
        entry.task       = task;

        entries_[name] = entry;
    }

    cond_.notify_all();
    return true;
}

bool TimerService::remove(const std::string& name)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.erase(name) > 0;
}

void TimerService::start()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (running_)
    {
        return;
    }

    quit_    = false;
    running_ = true;
    worker_  = std::thread(&TimerService::loop, this);
}

void TimerService::stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_)
        {
            return;
        }
        quit_ = true;
    }

    cond_.notify_all();

    if (worker_.joinable())
    {
        worker_.join();
    }

    std::lock_guard<std::mutex> lock(mutex_);
    running_ = false;
}

void TimerService::loop()
{
    while (true)
    {
        std::vector<Task> due;

        {
            std::unique_lock<std::mutex> lock(mutex_);
            cond_.wait_for(lock, std::chrono::milliseconds(50));

            if (quit_)
            {
                return;
            }

            uint64_t now = nowMs();
            for (std::map<std::string, Entry>::iterator it = entries_.begin();
                 it != entries_.end(); ++it)
            {
                if (now >= it->second.nextDueMs)
                {
                    it->second.nextDueMs = now + it->second.intervalMs;
                    due.push_back(it->second.task);
                }
            }
        }

        // 锁外执行任务，避免任务体内再访问定时器造成死锁
        for (size_t i = 0; i < due.size(); ++i)
        {
            due[i]();
        }
    }
}

} // namespace check
