#include "business_layer/security_service.h"

namespace check
{

bool SecurityService::check(const BusinessMessage& message, std::string& reason)
{
    if (message.type.empty())
    {
        reason = "empty message type";
        return false;
    }

    if (!checkSchema(message, reason))
    {
        return false;
    }

    // TODO 权限校验 / 身份校验（token、白名单、工号）
    return true;
}

bool SecurityService::checkSchema(const BusinessMessage& message, std::string& reason)
{
    // 控制类指令必须带 deviceId
    if (message.type.compare(0, 4, "cmd.") == 0 &&
        message.type != "cmd.inspect.start")
    {
        if (message.deviceId().empty())
        {
            reason = "missing deviceId";
            return false;
        }
    }
    return true;
}

} // namespace check
