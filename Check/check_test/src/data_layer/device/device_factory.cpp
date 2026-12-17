#include "data_layer/device/device_factory.h"

#include <utility>

#include "common/log/logger.h"
#include "data_layer/device/builtin_factories.h"
#include "data_layer/device/device_base.h"

namespace check
{

DeviceFactoryRegistry& DeviceFactoryRegistry::instance()
{
    static DeviceFactoryRegistry registry;
    return registry;
}

void DeviceFactoryRegistry::add(std::unique_ptr<DeviceFactory> factory)
{
    if (!factory)
    {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    factories_[factory->type()] = std::move(factory);
}

std::unique_ptr<DeviceBase> DeviceFactoryRegistry::create(
    const DeviceSpec& spec,
    NetworkGatewayService& gateway,
    FrameBuffer& frameBuffer,
    DeviceDataBuffer& dataBuffer) const
{
    std::lock_guard<std::mutex> lock(mutex_);

    std::map<DeviceType, std::unique_ptr<DeviceFactory> >::const_iterator it =
        factories_.find(spec.type);

    if (it == factories_.end() || !it->second)
    {
        LOG_WARN("DeviceFactoryRegistry 未注册该设备类型 type=%s id=%s，跳过",
                 spec.typeName.c_str(), spec.id.c_str());
        return std::unique_ptr<DeviceBase>();
    }

    return it->second->create(spec, gateway, frameBuffer, dataBuffer);
}

bool DeviceFactoryRegistry::supports(DeviceType type) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return factories_.find(type) != factories_.end();
}

void DeviceFactoryRegistry::registerBuiltins()
{
    std::lock_guard<std::mutex> lock(mutex_);

    if (builtinsRegistered_)
    {
        return;
    }

    // 此处直接插入，避免与 add() 重复加锁
    factories_[DeviceType::SERIAL_CAMERA] =
        std::unique_ptr<DeviceFactory>(new SerialCameraFactory());
    factories_[DeviceType::NETWORK_CAMERA] =
        std::unique_ptr<DeviceFactory>(new NetworkCameraFactory());
    factories_[DeviceType::PLC] =
        std::unique_ptr<DeviceFactory>(new PlcFactory());
    factories_[DeviceType::GATEWAY] =
        std::unique_ptr<DeviceFactory>(new GatewayFactory());
    factories_[DeviceType::GPIO_LIGHT] =
        std::unique_ptr<DeviceFactory>(new GpioLightFactory());
    factories_[DeviceType::CONVEYOR] =
        std::unique_ptr<DeviceFactory>(new ConveyorFactory());
    factories_[DeviceType::PROBE] =
        std::unique_ptr<DeviceFactory>(new ProbeFactory());

    builtinsRegistered_ = true;

    LOG_INFO("设备工厂注册完成: 串口相机 / 网络相机 / PLC / 网关 / GPIO灯 / 传输带 / 探头（共 %u 类）",
             (unsigned)factories_.size());
}

} // namespace check
