#ifndef CHECK_DATA_DEVICE_MANAGER_H
#define CHECK_DATA_DEVICE_MANAGER_H

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "common/buffer/buffer.h"
#include "common/config/device_spec.h"
#include "data_layer/device/device_base.h"
#include "data_layer/device/network_gateway_service.h"

namespace check
{

/*
    数据层 · 设备管理（核心）
    1) 全局设备表：key = 设备 ID，value = 设备父类对象；
    2) 子设备由父设备内部收敛，不入全局表；
    3) 独立轮询线程周期采集数据、检查在线状态，异常时指数退避；
    4) 所有设备内置状态缓冲，上层优先读缓存。
*/
class DeviceManager
{
public:
    DeviceManager(NetworkGatewayService& gateway,
                  FrameBuffer& frameBuffer,
                  DeviceDataBuffer& dataBuffer);
    ~DeviceManager();

    // 由配置组装设备对象并加入设备表
    bool load(const std::vector<DeviceSpec>& configs);

    bool initAll();
    bool startAll();
    bool stopAll();

    // 轮询线程
    void startPolling();
    void stopPolling();
    bool polling() const { return polling_; }

    DeviceBase*       get(const DeviceId& id);
    size_t            count() const;
    std::vector<DeviceId> ids() const;

    FrameBuffer&      frameBuffer() { return frameBuffer_; }
    DeviceDataBuffer& dataBuffer() { return dataBuffer_; }

private:
    void pollLoop();

    NetworkGatewayService&                              gateway_;
    FrameBuffer&                                        frameBuffer_;
    DeviceDataBuffer&                                   dataBuffer_;

    mutable std::mutex                                  mutex_;
    std::map<DeviceId, std::unique_ptr<DeviceBase> >    table_;

    // 每台设备的下次轮询时刻（毫秒）。各设备按自己的 poll_interval_ms 采样，
    // 不能统一用一个周期：探头要 20 ms 才抓得住短脉冲，相机 1000 ms 就够。
    std::map<DeviceId, uint64_t>                        nextPollMs_;

    std::thread                                         pollThread_;
    bool                                                polling_ = false;
    bool                                                started_ = false;
    bool                                                quit_    = false;
};

} // namespace check

#endif // CHECK_DATA_DEVICE_MANAGER_H
