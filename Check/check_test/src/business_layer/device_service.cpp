#include "business_layer/device_service.h"

#include "common/log/logger.h"

namespace check
{

DeviceService::DeviceService(DeviceManager& devices, AiService& ai)
    : devices_(devices), ai_(ai)
{
}

bool DeviceService::handle(const BusinessMessage& message)
{
    if (message.type == "cmd.device.capture")
    {
        return handleDeviceCapture(message);
    }

    LOG_WARN("DeviceService 未注册的指令: %s", message.type.c_str());
    return false;
}

bool DeviceService::handleDeviceCapture(const BusinessMessage& message)
{
    const std::string deviceId = message.deviceId();

    DeviceBase* device = devices_.get(deviceId);
    if (device == nullptr)
    {
        LOG_ERROR("DeviceService 拍照失败，设备不存在: %s", deviceId.c_str());
        return false;
    }

    // 单设备拍照：只下发指令。取帧、灯光联动、识别与判定属于
    // 完整检测流程，由 InspectionService 编排。
    return device->writeCommand("CAPTURE");
}

} // namespace check
