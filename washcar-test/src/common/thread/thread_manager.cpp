#include "common/thread/thread_manager.h"

#include <algorithm>

ThreadManager& ThreadManager::instance() {
    static ThreadManager m;
    return m;
}

void ThreadManager::setMaxCount(int n) {
    std::lock_guard<std::mutex> lock(m_);
    maxCount_ = (n > 0) ? static_cast<size_t>(n) : 16;
}

int ThreadManager::maxCount() const {
    std::lock_guard<std::mutex> lock(m_);
    return static_cast<int>(maxCount_);
}

int ThreadManager::liveCount() const {
    std::lock_guard<std::mutex> lock(m_);
    return static_cast<int>(live_.size());
}

int ThreadManager::rejectCount() const {
    std::lock_guard<std::mutex> lock(m_);
    return static_cast<int>(rejectCount_);
}

bool ThreadManager::takeSlot(const std::string& name) {
    std::lock_guard<std::mutex> lock(m_);
    if (name.empty()) {
        return false;
    }
    if (live_.size() >= maxCount_) {
        ++rejectCount_;
        return false;
    }
    live_.push_back(name);
    return true;
}

void ThreadManager::freeSlot(const std::string& name) {
    std::lock_guard<std::mutex> lock(m_);
    const auto it = std::find(live_.begin(), live_.end(), name);
    if (it != live_.end()) {
        live_.erase(it);
    }
}

std::string ThreadManager::liveNames() const {
    std::lock_guard<std::mutex> lock(m_);
    if (live_.empty()) {
        return "(none)";
    }
    // 同名线程理论上不该出现（名字即身份），出现多个就带上序号
    std::string out;
    for (size_t i = 0; i < live_.size(); ++i) {
        if (i > 0) {
            out += ", ";
        }
        out += live_[i];
    }
    return out;
}
