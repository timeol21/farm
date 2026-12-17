#include "presentation_layer/codec/message_codec.h"

#include "common/log/logger.h"
#include "common/types.h"

namespace check
{

bool MessageCodec::decode(const std::string& raw, BusinessMessage& out)
{
    if (raw.empty())
    {
        return false;
    }

    if (!BusinessMessage::fromJson(raw, out))
    {
        LOG_WARN("MessageCodec::decode 报文非法，长度=%u", (unsigned)raw.size());
        return false;
    }

    LOG_DEBUG("MessageCodec::decode type=%s source=%s",
              out.type.c_str(), out.source.c_str());
    return true;
}

bool MessageCodec::encode(const BusinessMessage& message, std::string& raw)
{
    raw = message.toJson();
    return !raw.empty();
}

BusinessMessage MessageCodec::makeEvent(const std::string& type,
                                        const std::string& source,
                                        const nlohmann::json& payload)
{
    BusinessMessage message;
    message.type        = type;
    message.source      = source;
    message.timestampMs = nowMs();
    message.payload     = payload;
    return message;
}

} // namespace check
