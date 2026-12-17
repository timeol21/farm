#include "common/contract/business_message.h"

#include "common/types.h"

namespace check
{

std::string BusinessMessage::toJson() const
{
    nlohmann::json root;
    root["type"]      = type;
    root["source"]    = source;
    root["requestId"] = requestId;
    root["ts"]        = timestampMs;
    root["payload"]   = payload;

    return root.dump();
}

bool BusinessMessage::fromJson(const std::string& text, BusinessMessage& out)
{
    nlohmann::json root;
    try
    {
        root = nlohmann::json::parse(text);
    }
    catch (const std::exception&)
    {
        return false;
    }

    if (!root.is_object())
    {
        return false;
    }

    out = BusinessMessage();
    out.type      = root.value("type", std::string());
    out.source    = root.value("source", std::string("unknown"));
    out.requestId = root.value("requestId", std::string());
    out.timestampMs = root.value("ts", (uint64_t)0);
    out.payload   = root.contains("payload") ? root["payload"] : nlohmann::json::object();

    if (out.timestampMs == 0)
    {
        out.timestampMs = nowMs();
    }

    return !out.type.empty();
}

std::string BusinessMessage::deviceId() const
{
    if (!payload.is_object() || !payload.contains("deviceId"))
    {
        return std::string();
    }
    return payload["deviceId"].is_string() ? payload["deviceId"].get<std::string>()
                                           : std::string();
}

std::string BusinessMessage::command() const
{
    if (!payload.is_object() || !payload.contains("command"))
    {
        return std::string();
    }
    return payload["command"].is_string() ? payload["command"].get<std::string>()
                                          : std::string();
}

} // namespace check
