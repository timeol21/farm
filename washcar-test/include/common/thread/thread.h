#pragma once

// =============================================================================
// Thread —— 一个线程对象（线程本体，管生命周期）
//
// 语义与 std::thread 基本一致，但多了三件事：
//   1. start(name, fn) 先向 ThreadManager 要一个名额，超过预算返回 false 不抛异常；
//   2. 线程体统一包了 try/catch —— 循环里抛异常只死这一条线程，
//      不会 std::terminate() 把整个进程带走（洗车现场"莫名重启"的常见根因）；
//   3. 线程函数返回时自动从名额表里销号（不等 join），ThreadManager 的 liveCount()
//      始终是真实存活数。
//
// 它不是线程池，也不负责"有哪些线程"——那是 ThreadManager 的事。
// 用法（每个需要线程的类持有一个成员即可）：
//
//   Thread thread_;                                  // 成员
//   thread_.start("acquisition", [this]{ loop(); }); // false = 超预算/已在跑 → 自己降级
//   thread_.join();                                  // 或析构时自动 join
// =============================================================================

#include <functional>
#include <string>
#include <thread>

class Thread {
public:
    Thread() = default;
    ~Thread();

    Thread(Thread&&) noexcept;
    Thread& operator=(Thread&&) noexcept;
    Thread(const Thread&) = delete;
    Thread& operator=(const Thread&) = delete;

    /// 起线程。失败（超预算 / 已经在跑 / name 为空 / fn 为空）返回 false。
    bool start(const std::string& name, std::function<void()> fn);

    void join();
    bool joinable() const;

    const std::string& name() const { return name_; }

private:
    std::string name_;
    std::thread thread_;
};
