#include "common/thread/thread.h"

#include "common/log/log_manager.h"
#include "common/thread/thread_manager.h"

#include <exception>
#include <utility>

namespace {
/// 线程函数返回/异常退出时自动归还名额。放成 RAII，保证任何返回路径都会减。
class SlotGuard {
public:
    explicit SlotGuard(const std::string& name) : name_(name) {}
    ~SlotGuard() { ThreadManager::instance().freeSlot(name_); }
    SlotGuard(const SlotGuard&) = delete;
    SlotGuard& operator=(const SlotGuard&) = delete;

private:
    std::string name_;
};
}  // namespace

Thread::~Thread() {
    join();
}

Thread::Thread(Thread&& other) noexcept
    : name_(std::move(other.name_)), thread_(std::move(other.thread_)) {
    other.name_.clear();
}

Thread& Thread::operator=(Thread&& other) noexcept {
    if (this != &other) {
        join();
        name_ = std::move(other.name_);
        thread_ = std::move(other.thread_);
        other.name_.clear();
    }
    return *this;
}

bool Thread::start(const std::string& name, std::function<void()> fn) {
    if (!fn) {
        return false;
    }
    if (thread_.joinable()) {
        LOG_WARNING("[Thread] " + name + " 已启动，忽略重复 start()");
        return false;
    }
    if (!ThreadManager::instance().takeSlot(name)) {
        LOG_ERROR("[Thread] 线程数已达上限 " + std::to_string(ThreadManager::instance().maxCount())
                  + "，拒绝启动: " + name
                  + "（现有: " + ThreadManager::instance().liveNames() + "）");
        return false;
    }

    name_ = name;
    thread_ = std::thread([name, fn]() {
        SlotGuard guard(name);
        try {
            fn();
        } catch (const std::exception& e) {
            // 任一循环里抛异常只结束这一条线程，绝不让整个进程 abort
            LoggerManager::instance().log("work", LogLevel::ERROR,
                                          "[Thread] " + name + " 异常退出: " + e.what());
        } catch (...) {
            LoggerManager::instance().log("work", LogLevel::ERROR,
                                          "[Thread] " + name + " 异常退出: 未知异常");
        }
    });
    return true;
}

void Thread::join() {
    if (thread_.joinable()) {
        thread_.join();
    }
    name_.clear();
}

bool Thread::joinable() const {
    return thread_.joinable();
}
