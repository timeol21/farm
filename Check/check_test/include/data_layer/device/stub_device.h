#ifndef CHECK_DATA_DEVICE_STUB_DEVICE_H
#define CHECK_DATA_DEVICE_STUB_DEVICE_H

#include "data_layer/device/device_base.h"

namespace check
{

/*
    数据层 · 通用桩设备（框架阶段的产品实现）
    行为：start() 直接置为在线，poll() 空转。
    定位：它是"具体产品"的占位实现，由各具体工厂产出。
          接入真实硬件时，在对应工厂内替换为该类型的产品类
          （SerialCameraDevice / PlcDevice / GatewayDevice / GpioLightDevice），
          本类保留作为无硬件环境的回归替身。
*/
class StubDevice : public DeviceBase
{
public:
    StubDevice(const DeviceSpec& config,
               NetworkGatewayService& gateway,
               FrameBuffer& frameBuffer,
               DeviceDataBuffer& dataBuffer)
        : DeviceBase(config, gateway, frameBuffer, dataBuffer)
    {
    }

    bool start() override;
    bool poll() override;

    // 灯 / 继电器类设备既无串口也无网络会话，基类会判为"无可用会话"。
    // 桩阶段把常见开关指令视为成功，让业务链路可验证。
    bool writeCommand(const std::string& command) override;
};

} // namespace check

#endif // CHECK_DATA_DEVICE_STUB_DEVICE_H
