#ifndef CHECK_DATA_DEVICE_FACTORY_H
#define CHECK_DATA_DEVICE_FACTORY_H

#include <map>
#include <memory>
#include <mutex>

#include "common/config/device_spec.h"
#include "common/types.h"

namespace check
{

class DeviceBase;
class NetworkGatewayService;
class FrameBuffer;
class DeviceDataBuffer;

/*
    工厂方法 · 抽象工厂
    每个设备类型对应一个具体工厂子类，由子类决定实例化哪个产品类。
    与简单工厂的区别：新增设备类型时只新增一个工厂子类并注册，
                      不改动本文件，也不改动任何已有工厂（开闭原则）。
    约束：工厂只做"配置 → 对象"的创建，不做 init/start（那是 DeviceManager 的职责）。
*/
class DeviceFactory
{
public:
    virtual ~DeviceFactory() = default;

    // 该工厂负责的设备类型
    virtual DeviceType type() const = 0;
    virtual const char* name() const = 0;

    // 创建产品；配置不合法时返回空指针
    virtual std::unique_ptr<DeviceBase> create(
        const DeviceSpec& spec,
        NetworkGatewayService& gateway,
        FrameBuffer& frameBuffer,
        DeviceDataBuffer& dataBuffer) const = 0;
};

/*
    工厂注册表
    按 DeviceType 保存具体工厂，启动阶段注册一次，运行期只读。
    未注册的类型返回空指针，由调用方告警（不再静默回退到默认实现）。
*/
class DeviceFactoryRegistry
{
public:
    static DeviceFactoryRegistry& instance();

    // 注册具体工厂；同类型重复注册时后者覆盖前者
    void add(std::unique_ptr<DeviceFactory> factory);

    // 创建设备对象；未注册该类型返回空
    std::unique_ptr<DeviceBase> create(const DeviceSpec& spec,
                                       NetworkGatewayService& gateway,
                                       FrameBuffer& frameBuffer,
                                       DeviceDataBuffer& dataBuffer) const;

    bool supports(DeviceType type) const;

    // 注册内置的串口相机 / 网络相机 / PLC / 网关 / GPIO 工厂；可重复调用
    void registerBuiltins();

private:
    DeviceFactoryRegistry() = default;

    mutable std::mutex mutex_;
    std::map<DeviceType, std::unique_ptr<DeviceFactory> > factories_;
    bool builtinsRegistered_ = false;
};

} // namespace check

#endif // CHECK_DATA_DEVICE_FACTORY_H
