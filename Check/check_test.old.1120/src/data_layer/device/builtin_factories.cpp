#include "data_layer/device/builtin_factories.h"

#include "common/log/logger.h"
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
    return makeStub(spec, gateway, frameBuffer, dataBuffer);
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

} // namespace check
