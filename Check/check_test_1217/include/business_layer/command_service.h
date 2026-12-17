#ifndef CHECK_BUSINESS_COMMAND_SERVICE_H
#define CHECK_BUSINESS_COMMAND_SERVICE_H

#include <string>

#include "common/buffer/buffer.h"
#include "common/contract/business_message.h"
#include "data_layer/device/device_manager.h"

namespace check
{

/*
    业务层 · 命令服务
    负责设备下发指令的业务级管理，内置接收队列。
    执行路径：命令服务 → 数据层设备接口 → 南向网关会话发原始报文。
*/
class CommandService
{
public:
    explicit CommandService(DeviceManager& devices);

    // 业务级下发（从队列取一条处理）
    bool submit(const BusinessMessage& message);

    // 处理接收队列中的全部待下发指令，返回处理条数
    size_t drain();

    MessageQueue& queue() { return queue_; }

private:
    DeviceManager& devices_;
    MessageQueue   queue_;
};

} // namespace check

#endif // CHECK_BUSINESS_COMMAND_SERVICE_H
