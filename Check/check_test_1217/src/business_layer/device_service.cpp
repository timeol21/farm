#include "business_layer/device_service.h"

#include "common/buffer/buffer.h"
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
    if (message.type == "cmd.inspect.start")
    {
        return handleInspectStart(message);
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

    // TODO 真实实现：触发设备拍照 → 等待帧就绪 → 写入帧缓冲
    return device->writeCommand("CAPTURE");
}

bool DeviceService::handleInspectStart(const BusinessMessage& message)
{
    const std::string deviceId = message.deviceId();

    std::string summary;
    const bool  ok = runInspection(deviceId, summary);

    LOG_INFO("DeviceService 检测完成 ok=%d summary=%s", (int)ok, summary.c_str());
    return ok;
}

bool DeviceService::runInspection(const std::string& deviceId, std::string& summary)
{
    // 1) 从帧缓冲取最新帧（上层只读缓存，不直连硬件）
    Frame frame;
    if (!devices_.frameBuffer().get(deviceId, frame))
    {
        // [STUB] 无帧时用空帧继续走通链路，硬件接入后此处改为直接失败
        LOG_WARN("[STUB] 帧缓冲无数据 device=%s，使用空帧继续", deviceId.c_str());
    }

    // 2) AI 识别
    AiService::DetectResult result = ai_.detect(frame);

    // 3) 判定 + 结果组装（TODO 判定规则、多相机汇总、NG 处置）
    char buffer[256] = {0};
    ::snprintf(buffer, sizeof(buffer),
               "device=%s ok=%d label=%s score=%.2f count=%d",
               deviceId.c_str(), (int)result.ok, result.label.c_str(),
               result.score, result.count);
    summary = buffer;

    return result.ok;
}

} // namespace check
