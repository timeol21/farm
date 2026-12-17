#ifndef CHECK_DATA_LAYER_H
#define CHECK_DATA_LAYER_H

#include <string>
#include <vector>

#include "common/buffer/buffer.h"
#include "common/config/device_spec.h"
#include "data_layer/device/device_manager.h"
#include "data_layer/device/network_gateway_service.h"

namespace check
{

/*
    数据层 · 层聚合入口
    职责：对外只暴露 init / start / stop 三个动作，
          内部完成设备配置装载、设备对象创建、南向通道启动、轮询线程拉起。
    约束：只依赖 common 与同层内的 device（含南向通道 network_gateway_service），
          不得引用业务层或表现层。
    设备配置：由 ConfigManager 解析为 DeviceSpec 列表后注入，本层不读 JSON。
    层间缓冲：FrameBuffer / DeviceDataBuffer 由外部注入（main 统一创建），
              本层只写入，不负责生命周期。
*/
class DataLayer
{
public:
    DataLayer(FrameBuffer& frameBuffer, DeviceDataBuffer& dataBuffer);
    ~DataLayer();

    DataLayer(const DataLayer&) = delete;
    DataLayer& operator=(const DataLayer&) = delete;

    bool init();
    bool start();
    void stop();

    // 供业务层读取设备表（业务层 → 数据层，属允许方向）
    DeviceManager& devices() { return devices_; }

private:
    // 按小时分区创建 raw / result / archive 目录，并校验路径是否可用
    void prepareImageDirs(const std::vector<DeviceSpec>& configs);

    NetworkGatewayService gateway_;
    DeviceManager         devices_;
    bool                  started_ = false;
};

} // namespace check

#endif // CHECK_DATA_LAYER_H
