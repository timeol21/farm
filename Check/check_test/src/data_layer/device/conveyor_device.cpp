#include "data_layer/device/conveyor_device.h"

#include "common/log/logger.h"
#include "common/stub_mode.h"
#include "data_layer/device/line_sim.h"

namespace check
{

ConveyorDevice::ConveyorDevice(const DeviceSpec& config,
                               NetworkGatewayService& gateway,
                               FrameBuffer& frameBuffer,
                               DeviceDataBuffer& dataBuffer)
    : DeviceBase(config, gateway, frameBuffer, dataBuffer)
{
}

ConveyorDevice* ConveyorDevice::from(DeviceBase* device)
{
    if (device == nullptr || device->type() != DeviceType::CONVEYOR)
    {
        return nullptr;
    }
    return dynamic_cast<ConveyorDevice*>(device);
}

bool ConveyorDevice::start()
{
    if (!DeviceBase::start())
    {
        return false;
    }

    LOG_INFO("传输带[%s] 就绪：送料 %d ms / 退料 %d ms / 停稳 %d ms（驱动实现为空）",
             id().c_str(), config_.conveyor.forwardMs,
             config_.conveyor.reverseMs, config_.conveyor.settleMs);

    // 全桩模式：把"一个件距的行程时间"告诉虚拟产线，
    // 这样探头信号与业务层的超时参数同量纲（详见 line_sim.h）
    if (StubMode::enabled())
    {
        LineSim::instance().configure(config_.conveyor.forwardMs);
    }
    return true;
}

bool ConveyorDevice::forward()
{
    // [STUB] 真实实现：拉高方向脚 + 使能继电器，或向 PLC 写运行字
    direction_ = 1;
    moving_.store(true);
    LOG_INFO("[STUB] 传输带[%s] 正转（送料）", id().c_str());

    // 全桩模式：虚拟产线跟随电机方向推进，探头才有信号
    if (StubMode::enabled())
    {
        LineSim::instance().setMotion(1);
    }
    return true;
}

bool ConveyorDevice::reverse()
{
    // [STUB] 真实实现：方向脚取反后再使能
    direction_ = -1;
    moving_.store(true);
    LOG_INFO("[STUB] 传输带[%s] 反转（退料）", id().c_str());

    if (StubMode::enabled())
    {
        LineSim::instance().setMotion(-1);
    }
    return true;
}

bool ConveyorDevice::stopMotion()
{
    // [STUB] 真实实现：拉低使能，等待变频器/继电器反馈到位
    direction_ = 0;
    moving_.store(false);
    LOG_INFO("[STUB] 传输带[%s] 停止", id().c_str());

    if (StubMode::enabled())
    {
        LineSim::instance().setMotion(0);
    }
    return true;
}

bool ConveyorDevice::writeCommand(const std::string& command)
{
    if (command == "FORWARD")
    {
        return forward();
    }
    if (command == "REVERSE")
    {
        return reverse();
    }
    if (command == "STOP")
    {
        return stopMotion();
    }
    return DeviceBase::writeCommand(command);
}

bool ConveyorDevice::poll()
{
    // 传输带无周期性数据，仅维持在线状态
    publishState(DeviceState::ONLINE);
    return true;
}

} // namespace check
