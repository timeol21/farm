#ifndef CHECK_PRESENTATION_MESSAGE_CODEC_H
#define CHECK_PRESENTATION_MESSAGE_CODEC_H

#include <string>

#include "common/contract/business_message.h"

namespace check
{

/*
    表现层 · 编解码器
    职责：原始网络字节流 ↔ 标准化业务消息对象 双向转换。
    约束：本层只做解析/路由/序列化，不承载业务判断。
*/
class MessageCodec
{
public:
    // 上行：原始报文 → 业务消息
    static bool decode(const std::string& raw, BusinessMessage& out);

    // 下行：业务消息 → 原始报文
    static bool encode(const BusinessMessage& message, std::string& raw);

    // 下行快捷构造：状态/告警类上报
    static BusinessMessage makeEvent(const std::string& type,
                                     const std::string& source,
                                     const nlohmann::json& payload);
};

} // namespace check

#endif // CHECK_PRESENTATION_MESSAGE_CODEC_H
