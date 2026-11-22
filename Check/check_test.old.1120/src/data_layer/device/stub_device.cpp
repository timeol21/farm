#include "data_layer/device/stub_device.h"

#include "common/log/logger.h"

namespace check
{

bool StubDevice::start()
{
    // [STUB] 硬件未接入，直接置为在线，保证框架可跑通
    publishState(DeviceState::ONLINE);
    LOG_INFO("[STUB] device[%s] start type=%s", id().c_str(), toString(type()));
    return true;
}

bool StubDevice::poll()
{
    // [STUB] 真实实现：串口拍照 / Modbus 读寄存器 / RTSP 取帧
    return true;
}

} // namespace check
