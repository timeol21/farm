#ifndef CHECK_COMMON_BUFFER_H
#define CHECK_COMMON_BUFFER_H

#include <cstddef>
#include <deque>
#include <map>
#include <mutex>
#include <string>

#include "common/types.h"

namespace check
{

/*
    缓冲类（基础设施）—— 全系统统一的内存缓冲管理中心。
    仅对外暴露所需接口，内部自行加锁（线程安全模型：std::mutex）。
    三个子缓冲各自独立设置容量阈值与溢出策略。
*/

// 溢出策略
enum class OverflowPolicy
{
    DROP_OLDEST = 0,   // 丢弃最旧
    REJECT_NEW         // 直接拒绝
};

// 1) 消息队列缓冲（接收队列 / 发送队列）
class MessageQueue
{
public:
    explicit MessageQueue(size_t capacity = 1024,
                          OverflowPolicy policy = OverflowPolicy::DROP_OLDEST);

    bool   push(const std::string& message);
    bool   tryPop(std::string& message);
    size_t size() const;
    void   clear();

private:
    mutable std::mutex   mutex_;
    std::deque<std::string> queue_;
    size_t               capacity_;
    OverflowPolicy       policy_;
};

// 2) 帧缓冲（每个设备的最新一帧）
class FrameBuffer
{
public:
    void  update(const DeviceId& id, const Frame& frame);
    bool  get(const DeviceId& id, Frame& out) const;
    bool  erase(const DeviceId& id);
    size_t size() const;

private:
    mutable std::mutex          mutex_;
    std::map<DeviceId, Frame>   frames_;
};

// 3) 设备数据缓冲（设备状态 / 数据 / 告警）
class DeviceDataBuffer
{
public:
    void  update(const DeviceId& id, const DeviceData& data);
    bool  get(const DeviceId& id, DeviceData& out) const;
    bool  erase(const DeviceId& id);
    size_t size() const;

private:
    mutable std::mutex              mutex_;
    std::map<DeviceId, DeviceData>  data_;
};

} // namespace check

#endif // CHECK_COMMON_BUFFER_H
