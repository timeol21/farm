#include "common/buffer/buffer.h"

namespace check
{

// ---------------- MessageQueue ----------------

MessageQueue::MessageQueue(size_t capacity, OverflowPolicy policy)
    : capacity_(capacity == 0 ? 1 : capacity), policy_(policy)
{
}

bool MessageQueue::push(const std::string& message)
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (queue_.size() >= capacity_)
    {
        if (policy_ == OverflowPolicy::REJECT_NEW)
        {
            return false;
        }
        queue_.pop_front();     // 丢弃最旧
    }

    queue_.push_back(message);
    return true;
}

bool MessageQueue::tryPop(std::string& message)
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (queue_.empty())
    {
        return false;
    }

    message = queue_.front();
    queue_.pop_front();
    return true;
}

size_t MessageQueue::size() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
}

void MessageQueue::clear()
{
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.clear();
}

// ---------------- FrameBuffer ----------------

void FrameBuffer::update(const DeviceId& id, const Frame& frame)
{
    std::lock_guard<std::mutex> lock(mutex_);
    frames_[id] = frame;
}

bool FrameBuffer::get(const DeviceId& id, Frame& out) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::map<DeviceId, Frame>::const_iterator it = frames_.find(id);
    if (it == frames_.end())
    {
        return false;
    }
    out = it->second;
    return true;
}

bool FrameBuffer::erase(const DeviceId& id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return frames_.erase(id) > 0;
}

size_t FrameBuffer::size() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return frames_.size();
}

// ---------------- DeviceDataBuffer ----------------

void DeviceDataBuffer::update(const DeviceId& id, const DeviceData& data)
{
    std::lock_guard<std::mutex> lock(mutex_);
    data_[id] = data;
}

bool DeviceDataBuffer::get(const DeviceId& id, DeviceData& out) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::map<DeviceId, DeviceData>::const_iterator it = data_.find(id);
    if (it == data_.end())
    {
        return false;
    }
    out = it->second;
    return true;
}

bool DeviceDataBuffer::erase(const DeviceId& id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return data_.erase(id) > 0;
}

size_t DeviceDataBuffer::size() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return data_.size();
}

} // namespace check
