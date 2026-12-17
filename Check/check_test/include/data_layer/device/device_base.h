#ifndef CHECK_DATA_DEVICE_BASE_H
#define CHECK_DATA_DEVICE_BASE_H

#include <string>

#include "common/types.h"
#include "common/config/device_spec.h"

namespace check
{

class NetworkGatewayService;
class FrameBuffer;
class DeviceDataBuffer;
class DeviceManager;

/*
    数据层 · 设备父类
    所有真实/虚拟设备继承本类。设备表统一存放 DeviceBase*。
    子设备（PLC/NVR/网关下的点位、通道、传感器）不进全局设备表，
    由父设备内部收敛管理。
*/
class DeviceBase
{
public:
    DeviceBase(const DeviceSpec& config,
               NetworkGatewayService& gateway,
               FrameBuffer& frameBuffer,
               DeviceDataBuffer& dataBuffer);
    virtual ~DeviceBase() = default;

    const DeviceId&   id() const { return config_.id; }
    const std::string& name() const { return config_.name; }
    DeviceType        type() const { return config_.type; }
    DeviceState       state() const { return state_; }
    const DeviceSpec& config() const { return config_; }

    // 生命周期
    virtual bool init();
    virtual bool start();
    virtual bool stop();

    // 读取设备数据：优先读缓冲（上层业务读缓存，不直连硬件）
    bool readData(DeviceData& out) const;

    // 下发控制（写操作直连协议会话）
    virtual bool writeCommand(const std::string& command);

    // 轮询一次（由 DeviceManager 轮询线程调用）
    virtual bool poll();

    /*
        依赖绑定：设备表装载完成后由 DeviceManager 统一调用。
        用于"设备依赖另一台设备"的情形（如探头挂在某台 PLC 上），
        避免工厂创建时反向依赖 DeviceManager 造成循环依赖。
        默认空实现，不关心的设备不用覆盖。
    */
    virtual void bind(DeviceManager& manager) { (void)manager; }

protected:
    // 子类更新自身缓存
    void publishState(DeviceState state);
    void publishFrame(const Frame& frame);

    DeviceSpec           config_;
    NetworkGatewayService& gateway_;
    FrameBuffer&           frameBuffer_;
    DeviceDataBuffer&      dataBuffer_;

    DeviceState state_ = DeviceState::OFFLINE;
    std::string sessionId_;
};

} // namespace check

#endif // CHECK_DATA_DEVICE_BASE_H
