#include "data_layer/device/builtin_factories.h"

#include "common/log/logger.h"
#include "common/stub_mode.h"
#include "data_layer/device/conveyor_device.h"
#include "data_layer/device/plc_device.h"
#include "data_layer/device/probe_device.h"
#include "data_layer/device/serial_camera_device.h"
#include "data_layer/device/stub_camera_device.h"
#include "data_layer/device/stub_device.h"
#include "data_layer/device/stub_probe_device.h"

namespace check
{

namespace
{
// 统一的产品构造入口：无硬件阶段各类型共用 StubDevice
std::unique_ptr<DeviceBase> makeStub(const DeviceSpec& spec,
                                     NetworkGatewayService& gateway,
                                     FrameBuffer& frameBuffer,
                                     DeviceDataBuffer& dataBuffer)
{
    return std::unique_ptr<DeviceBase>(
        new StubDevice(spec, gateway, frameBuffer, dataBuffer));
}
} // namespace

std::unique_ptr<DeviceBase> SerialCameraFactory::create(
    const DeviceSpec& spec,
    NetworkGatewayService& gateway,
    FrameBuffer& frameBuffer,
    DeviceDataBuffer& dataBuffer) const
{
    // 全桩模式（--stub）：不打开串口，拍照返回占位图
    if (StubMode::enabled())
    {
        return std::unique_ptr<DeviceBase>(
            new StubCameraDevice(spec, gateway, frameBuffer, dataBuffer));
    }

    // 串口拍照相机有真实产品实现（CDC 私有协议），不走通用桩
    return std::unique_ptr<DeviceBase>(
        new SerialCameraDevice(spec, gateway, frameBuffer, dataBuffer));
}

std::unique_ptr<DeviceBase> NetworkCameraFactory::create(
    const DeviceSpec& spec,
    NetworkGatewayService& gateway,
    FrameBuffer& frameBuffer,
    DeviceDataBuffer& dataBuffer) const
{
    return makeStub(spec, gateway, frameBuffer, dataBuffer);
}

std::unique_ptr<DeviceBase> PlcFactory::create(
    const DeviceSpec& spec,
    NetworkGatewayService& gateway,
    FrameBuffer& frameBuffer,
    DeviceDataBuffer& dataBuffer) const
{
    // 全桩模式：没有 485 链路，用通用桩（读写一律返回成功）
    if (StubMode::enabled())
    {
        return makeStub(spec, gateway, frameBuffer, dataBuffer);
    }

    // PLC 有真实的 485 通信实现（Modbus RTU），不走通用桩
    return std::unique_ptr<DeviceBase>(
        new PlcDevice(spec, gateway, frameBuffer, dataBuffer));
}

std::unique_ptr<DeviceBase> GatewayFactory::create(
    const DeviceSpec& spec,
    NetworkGatewayService& gateway,
    FrameBuffer& frameBuffer,
    DeviceDataBuffer& dataBuffer) const
{
    return makeStub(spec, gateway, frameBuffer, dataBuffer);
}

std::unique_ptr<DeviceBase> GpioLightFactory::create(
    const DeviceSpec& spec,
    NetworkGatewayService& gateway,
    FrameBuffer& frameBuffer,
    DeviceDataBuffer& dataBuffer) const
{
    return makeStub(spec, gateway, frameBuffer, dataBuffer);
}

std::unique_ptr<DeviceBase> ConveyorFactory::create(
    const DeviceSpec& spec,
    NetworkGatewayService& gateway,
    FrameBuffer& frameBuffer,
    DeviceDataBuffer& dataBuffer) const
{
    // 传输带有专属控制接口，不走通用桩
    return std::unique_ptr<DeviceBase>(
        new ConveyorDevice(spec, gateway, frameBuffer, dataBuffer));
}

std::unique_ptr<DeviceBase> ProbeFactory::create(
    const DeviceSpec& spec,
    NetworkGatewayService& gateway,
    FrameBuffer& frameBuffer,
    DeviceDataBuffer& dataBuffer) const
{
    // 全桩模式：信号来自虚拟产线，其余（消抖/边沿）逻辑与真实探头一致
    if (StubMode::enabled())
    {
        return std::unique_ptr<DeviceBase>(
            new StubProbeDevice(spec, gateway, frameBuffer, dataBuffer));
    }

    // 探头有真实采样/消抖/边沿统计逻辑，不走通用桩
    return std::unique_ptr<DeviceBase>(
        new ProbeDevice(spec, gateway, frameBuffer, dataBuffer));
}

} // namespace check
