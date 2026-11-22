#ifndef CHECK_BUSINESS_HALL_SERVICE_H
#define CHECK_BUSINESS_HALL_SERVICE_H

#include "business_layer/command_service.h"
#include "business_layer/device_service.h"
#include "business_layer/inspection_service.h"
#include "business_layer/security_service.h"
#include "common/contract/business_message.h"

namespace check
{

/*
    业务层 · 大厅类（统一入口）
    所有上行消息的唯一入口，统一调度分发。
    固定流程：接收消息 → 安全服务校验 → 分发至对应业务模块。

    分发表：
        cmd.device.capture    → DeviceService      （单设备拍照）
        cmd.device.control    → CommandService     （异步下发队列）
        cmd.inspect.start     → InspectionService  （整件检测流程）
        event.*               → 记录（后续接上报与告警）
*/
class HallService
{
public:
    HallService(SecurityService& security,
                DeviceService& device,
                CommandService& command,
                InspectionService& inspection);

    bool handle(const BusinessMessage& message);

    size_t processedCount() const { return processed_; }
    size_t rejectedCount() const { return rejected_; }

private:
    SecurityService&   security_;
    DeviceService&     device_;
    CommandService&    command_;
    InspectionService& inspection_;

    size_t processed_ = 0;
    size_t rejected_  = 0;
};

} // namespace check

#endif // CHECK_BUSINESS_HALL_SERVICE_H
