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

bool StubDevice::writeCommand(const std::string& command)
{
    // [STUB] 灯、继电器、相机触发这类没有网络会话的设备，
    // 基类会因 sessionId_ 为空而返回失败。桩阶段直接接受以下指令。
    if (command == "ON" || command == "OFF" ||
        command == "OPEN" || command == "CLOSE" ||
        command == "CAPTURE")
    {
        LOG_INFO("[STUB] device[%s] writeCommand(%s) 已接受（无真实驱动）",
                 id().c_str(), command.c_str());
        return true;
    }

    return DeviceBase::writeCommand(command);
}

} // namespace check
