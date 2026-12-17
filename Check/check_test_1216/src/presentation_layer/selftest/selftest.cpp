#include "presentation_layer/selftest/selftest.h"

#include <string>

#include "business_layer/hall_service.h"
#include "common/config/config_manager.h"
#include "common/contract/business_message.h"
#include "common/log/logger.h"
#include "presentation_layer/codec/message_codec.h"
#include "presentation_layer/router/web_router.h"

namespace check
{

int SelfTest::run(HallService& hall, WebRouter& router)
{
    LOG_INFO("---- 自检开始 ----");

    const std::string deviceId =
        ConfigManager::instance().system().getString("selftest.device_id", "cam_front");

    // 1) 上行：构造原始报文 → 解码为业务消息
    nlohmann::json payload;
    payload["deviceId"] = deviceId;
    payload["command"]  = "CAPTURE";

    BusinessMessage message =
        MessageCodec::makeEvent("cmd.device.capture", "selftest", payload);

    std::string raw;
    if (!MessageCodec::encode(message, raw))
    {
        LOG_ERROR("自检失败: 报文编码异常");
        return 2;
    }

    BusinessMessage decoded;
    if (!MessageCodec::decode(raw, decoded))
    {
        LOG_ERROR("自检失败: 报文解码异常");
        return 3;
    }

    // 2) 业务链路：大厅 → 安全 → 场景 / 指令
    if (!hall.handle(decoded))
    {
        LOG_WARN("自检: 业务处理返回失败（无硬件时属预期）");
    }

    // 3) 下行：模拟一次 HTTP 调用，验证路由与响应序列化
    WebRouter::HttpResponse response =
        router.handle("POST", "/api/device/capture", raw);

    LOG_INFO("自检 WebRouter: code=%d body=%s", response.code, response.body.c_str());

    if (response.code != 200)
    {
        LOG_ERROR("自检失败: 路由返回非 200");
        return 4;
    }

    LOG_INFO("---- 自检通过 ----");
    return 0;
}

} // namespace check
