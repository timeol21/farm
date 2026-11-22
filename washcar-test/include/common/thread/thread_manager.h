#pragma once

// =============================================================================
// ThreadManager —— 线程管理（全局名额表，进程里只有一个）
//
// 只管三件事，不起线程、不持有线程：
//   1. 名额：总数上限来自 concurrency.maxThreads（默认 16），满了就拒绝并记 ERROR，
//      不让某个循环无限起线程把盒子拖死；
//   2. 名单：当前活着的线程名，排查卡死时第一个要看的东西；
//   3. 拒绝次数：用来判断预算是不是配小了。
//
// 为什么不放到 common 里统一创建：那样 common 要依赖每一层（presentation /
// business / data），分层立刻倒挂。所以这里是"统一登记、分散持有"——
// 线程对象由各层自己的类持有（成员），启动时到这里占一个名额。
//
// 为什么不用"固定 N 个 worker 的线程池"：本项目的线程都是长驻阻塞循环
// （采集、两个泵、上报调度、采样），一个 worker 被一个循环占住就再也腾不出来。
// 池子比循环数少直接死锁，等于循环数则退化成一对一，只多一层任务队列的壳。
// 真正要防的是"线程无节制增长"，所以做的是有上限的登记 + 拒绝。
//
// 谁来调：只有 Thread::start 的 takeSlot / 线程结束时的 freeSlot。
// 业务代码只用上面的查询接口（maxCount / liveCount / liveNames / rejectCount）。
// =============================================================================

#include <mutex>
#include <string>
#include <vector>

class ThreadManager {
public:
    static ThreadManager& instance();

    /// 全局上限。由 Common::init 从 concurrency.maxThreads 读入，默认 16。
    void setMaxCount(int n);
    int  maxCount() const;

    /// 当前活着的线程数（线程函数返回即减，不等 join）
    int liveCount() const;

    /// "acquisition, uplink, ..." 形式的一行名单，启动/退出日志用
    std::string liveNames() const;

    /// 被上限挡下来的次数
    int rejectCount() const;

    // --- 仅供 Thread 调用 ---
    bool takeSlot(const std::string& name);   // 占一个名额，false = 已满
    void freeSlot(const std::string& name);   // 归还名额

private:
    ThreadManager() = default;

    mutable std::mutex m_;
    std::vector<std::string> live_;
    size_t maxCount_{16};
    size_t rejectCount_{0};
};
