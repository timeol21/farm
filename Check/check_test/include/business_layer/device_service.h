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
    承载"单台设备"的业务动作：拍照触发、单设备状态查询、指令下发。
    完整的检测流程（送料→多机位→识别→判定→入库→退料）在 InspectionService，
    本类只做原子动作，不编排流程。
*/
class DeviceService
{
public:
    DeviceService(DeviceManager& devices, AiService& ai);

    bool handle(const BusinessMessage& message);

private:
    bool handleDeviceCapture(const BusinessMessage& message);

    DeviceManager& devices_;
    AiService&     ai_;
};

} // namespace check

#endif // CHECK_BUSINESS_DEVICE_SERVICE_H
