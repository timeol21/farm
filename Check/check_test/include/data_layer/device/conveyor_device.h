#ifndef CHECK_DATA_DEVICE_CONVEYOR_DEVICE_H
#define CHECK_DATA_DEVICE_CONVEYOR_DEVICE_H

#include <atomic>

#include "data_layer/device/device_base.h"

namespace check
{

/*
    数据层 · 传输带（全系统唯一）

    职责边界（重要）：
      本类只负责"让电机正转 / 反转 / 停"，**不负责转多久**。
      转动时长、到位停稳、检测节拍属于工艺参数，由业务层按
      devices.json 的 conveyor 段驱动，本类不参与计时。
      这样换驱动方式（GPIO 继电器 / PLC 变频器 / 串口指令）时，
      业务层的检测流程一个字都不用改。

    当前状态：驱动实现为空（桩），每次调用只记录日志并返回成功。
              后续在 forward/reverse/stopMotion 内部补：
                - GPIO：写 /sys/class/gpio 或 libgpiod 控制方向脚 + 使能脚
                - PLC：经 NetworkGatewayService 下发线圈写指令
                - 变频器：串口/Modbus 写频率与启停字

    上层用法：
        DeviceBase* dev = devices.get(conveyorId);
        ConveyorDevice* cv = ConveyorDevice::from(dev);
        if (cv) { cv->forward(); ... cv->stopMotion(); }
*/
class ConveyorDevice : public DeviceBase
{
public:
    ConveyorDevice(const DeviceSpec& config,
                   NetworkGatewayService& gateway,
                   FrameBuffer& frameBuffer,
                   DeviceDataBuffer& dataBuffer);

    // 把 DeviceBase* 收敛为传输带接口；不是传输带（或为空）返回 nullptr
    static ConveyorDevice* from(DeviceBase* device);

    const ConveyorSpec& conveyorSpec() const { return config_.conveyor; }

    // 启动正转（送料）；不阻塞，停由调用方掌握
    bool forward();
    // 启动反转（退料）
    bool reverse();
    // 停止（正转/反转都走这里）
    bool stopMotion();

    bool moving() const { return moving_.load(); }

    // 生命周期与轮询
    bool start() override;
    bool poll() override;

    // 通用指令入口：FORWARD / REVERSE / STOP，便于上层统一走 writeCommand
    bool writeCommand(const std::string& command) override;

private:
    std::atomic<bool> moving_{false};
    int               direction_ = 0;    // 0=停 1=正转 -1=反转
};

} // namespace check

#endif // CHECK_DATA_DEVICE_CONVEYOR_DEVICE_H
