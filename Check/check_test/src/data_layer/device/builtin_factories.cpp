#include "data_layer/device/builtin_factories.h"

#include "common/log/logger.h"
#include "data_layer/device/conveyor_device.h"
#include "data_layer/device/serial_camera_device.h"
#include "data_layer/device/stub_device.h"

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
    return makeStub(spec, gateway, frameBuffer, dataBuffer);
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

} // namespace check
