#include "business_layer/hall_service.h"

#include "common/log/logger.h"

namespace check
{

HallService::HallService(SecurityService& security,
                         DeviceService& device,
                         CommandService& command,
                         InspectionService& inspection)
    : security_(security), device_(device), command_(command), inspection_(inspection)
{
}

bool HallService::handle(const BusinessMessage& message)
{
    LOG_INFO("HallService 收到消息 type=%s source=%s",
             message.type.c_str(), message.source.c_str());

    // 1) 安全校验
    std::string reason;
    if (!security_.check(message, reason))
    {
        ++rejected_;
        LOG_WARN("HallService 安全校验拒绝: %s", reason.c_str());
        return false;
    }

    // 2) 分发
    bool ok = false;

    if (message.type.compare(0, 4, "cmd.") == 0)
    {
        if (message.type == "cmd.inspect.start")
        {
            // 整件检测：投递给检测流程服务，异步执行，不阻塞收包线程
            ok = inspection_.submitCommand(message);
        }
        else if (message.type == "cmd.device.control")
        {
            // 设备控制类 → 命令服务（经队列异步下发）
            ok = command_.submit(message);
            command_.drain();
        }
        else
        {
            // 单设备动作（拍照等）→ 设备服务
            ok = device_.handle(message);
        }
    }
    else if (message.type.compare(0, 6, "event.") == 0)
    {
        // 事件类当前只记录，后续接上报与告警联动
        ok = true;
    }
    else
    {
        LOG_WARN("HallService 未知消息类型: %s", message.type.c_str());
    }

    if (ok)
    {
        ++processed_;
    }
    return ok;
}

} // namespace check
