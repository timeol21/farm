#ifndef CHECK_COMMON_CONTRACT_BUSINESS_MESSAGE_H
#define CHECK_COMMON_CONTRACT_BUSINESS_MESSAGE_H

#include <cstdint>
#include <string>

#include "nlohmann/json.hpp"

namespace check
{

/*
    统一业务消息（跨层契约）
    由表现层解析原始报文生成，业务层只认这个结构；业务层下行指令同样用它。
    放在 common/contract 而非某一层内，是为了让「表现层 → 业务层」与
    「业务层 → 表现层」都不产生对上层头文件的依赖，符合单向依赖约束。

    type 命名约定：<域>.<对象>.<动作>
        cmd.device.control      下发设备控制
        cmd.device.capture      触发拍照
        cmd.ai.detect           触发 AI 识别（由业务场景内部调用）
        event.device.status     设备状态上报
        event.device.alarm      设备告警上报
        event.inspect.result    检测结果上报
*/
struct BusinessMessage
{
    std::string    type;
    std::string    source;          // web / mqtt / tcp / internal / timer
    std::string    requestId;
    uint64_t       timestampMs = 0;

    nlohmann::json payload;

    std::string toJson() const;
    static bool fromJson(const std::string& text, BusinessMessage& out);

    std::string deviceId() const;
    std::string command() const;
};

} // namespace check

#endif // CHECK_COMMON_CONTRACT_BUSINESS_MESSAGE_H
