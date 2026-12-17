#ifndef CHECK_DATA_BUILTIN_FACTORIES_H
#define CHECK_DATA_BUILTIN_FACTORIES_H

#include "data_layer/device/device_factory.h"

namespace check
{

/*
    具体工厂：每种设备类型一个子类，只负责"造哪一种产品"。
    当前全部复用 StubDevice（无硬件阶段）；接入真实驱动后，
    只改对应工厂的 create()，不影响其他类型，也不影响注册表。
*/

class SerialCameraFactory : public DeviceFactory
{
public:
    DeviceType type() const override { return DeviceType::SERIAL_CAMERA; }
    const char* name() const override { return "SerialCameraFactory"; }

    std::unique_ptr<DeviceBase> create(const DeviceSpec& spec,
                                      NetworkGatewayService& gateway,
                                      FrameBuffer& frameBuffer,
                                      DeviceDataBuffer& dataBuffer) const override;
};

class NetworkCameraFactory : public DeviceFactory
{
public:
    DeviceType type() const override { return DeviceType::NETWORK_CAMERA; }
    const char* name() const override { return "NetworkCameraFactory"; }

    std::unique_ptr<DeviceBase> create(const DeviceSpec& spec,
                                      NetworkGatewayService& gateway,
                                      FrameBuffer& frameBuffer,
                                      DeviceDataBuffer& dataBuffer) const override;
};

class PlcFactory : public DeviceFactory
{
public:
    DeviceType type() const override { return DeviceType::PLC; }
    const char* name() const override { return "PlcFactory"; }

    std::unique_ptr<DeviceBase> create(const DeviceSpec& spec,
                                      NetworkGatewayService& gateway,
                                      FrameBuffer& frameBuffer,
                                      DeviceDataBuffer& dataBuffer) const override;
};

class GatewayFactory : public DeviceFactory
{
public:
    DeviceType type() const override { return DeviceType::GATEWAY; }
    const char* name() const override { return "GatewayFactory"; }

    std::unique_ptr<DeviceBase> create(const DeviceSpec& spec,
                                      NetworkGatewayService& gateway,
                                      FrameBuffer& frameBuffer,
                                      DeviceDataBuffer& dataBuffer) const override;
};

class GpioLightFactory : public DeviceFactory
{
public:
    DeviceType type() const override { return DeviceType::GPIO_LIGHT; }
    const char* name() const override { return "GpioLightFactory"; }

    std::unique_ptr<DeviceBase> create(const DeviceSpec& spec,
                                      NetworkGatewayService& gateway,
                                      FrameBuffer& frameBuffer,
                                      DeviceDataBuffer& dataBuffer) const override;
};

// 传输带：产出真实的 ConveyorDevice（不是通用桩），因为它有专属控制接口
class ConveyorFactory : public DeviceFactory
{
public:
    DeviceType type() const override { return DeviceType::CONVEYOR; }
    const char* name() const override { return "ConveyorFactory"; }

    std::unique_ptr<DeviceBase> create(const DeviceSpec& spec,
                                      NetworkGatewayService& gateway,
                                      FrameBuffer& frameBuffer,
                                      DeviceDataBuffer& dataBuffer) const override;
};

// 探头：产出真实的 ProbeDevice（信号来自所属 PLC 的 X 点）
class ProbeFactory : public DeviceFactory
{
public:
    DeviceType type() const override { return DeviceType::PROBE; }
    const char* name() const override { return "ProbeFactory"; }

    std::unique_ptr<DeviceBase> create(const DeviceSpec& spec,
                                      NetworkGatewayService& gateway,
                                      FrameBuffer& frameBuffer,
                                      DeviceDataBuffer& dataBuffer) const override;
};

} // namespace check

#endif // CHECK_DATA_BUILTIN_FACTORIES_H
