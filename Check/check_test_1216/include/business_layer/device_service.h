#ifndef CHECK_BUSINESS_DEVICE_SERVICE_H
#define CHECK_BUSINESS_DEVICE_SERVICE_H

#include <string>

#include "business_layer/ai_service.h"
#include "common/contract/business_message.h"
#include "data_layer/device/device_manager.h"

namespace check
{

/*
    业务层 · 设备服务
    承载设备相关的业务动作：拍照触发、检测流程编排、设备联动、状态判断、告警逻辑。
    典型的检测场景：取帧 → AI 识别 → 判定 → 结果上报（此处只搭骨架）。
*/
class DeviceService
{
public:
    DeviceService(DeviceManager& devices, AiService& ai);

    bool handle(const BusinessMessage& message);

    // 一次完整检测（骨架：仅走通调用链）
    bool runInspection(const std::string& deviceId, std::string& summary);

private:
    bool handleDeviceCapture(const BusinessMessage& message);
    bool handleInspectStart(const BusinessMessage& message);

    DeviceManager& devices_;
    AiService&     ai_;
};

} // namespace check

#endif // CHECK_BUSINESS_DEVICE_SERVICE_H
