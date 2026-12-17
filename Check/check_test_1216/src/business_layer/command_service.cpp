#include "business_layer/command_service.h"

#include "common/log/logger.h"

namespace check
{

CommandService::CommandService(DeviceManager& devices)
    : devices_(devices), queue_(512)
{
}

bool CommandService::submit(const BusinessMessage& message)
{
    return queue_.push(message.toJson());
}

size_t CommandService::drain()
{
    size_t handled = 0;
    std::string raw;

    while (queue_.tryPop(raw))
    {
        BusinessMessage message;
        if (!BusinessMessage::fromJson(raw, message))
        {
            LOG_WARN("CommandService 丢弃非法队列消息");
            continue;
        }

        const std::string deviceId = message.deviceId();
        DeviceBase* device = devices_.get(deviceId);
        if (device == nullptr)
        {
            LOG_WARN("CommandService 设备不存在: %s", deviceId.c_str());
            continue;
        }

        const std::string command = message.command();
        if (command.empty())
        {
            LOG_WARN("CommandService 指令为空 device=%s", deviceId.c_str());
            continue;
        }

        if (!device->writeCommand(command))
        {
            LOG_ERROR("CommandService 下发失败 device=%s command=%s",
                      deviceId.c_str(), command.c_str());
            continue;
        }

        LOG_INFO("CommandService 下发成功 device=%s command=%s",
                 deviceId.c_str(), command.c_str());
        ++handled;
    }

    return handled;
}

} // namespace check
