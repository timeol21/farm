#include "presentation_layer/selftest/selftest.h"

#include <chrono>
#include <string>
#include <thread>

#include "business_layer/hall_service.h"
#include "common/config/config_manager.h"
#include "common/contract/business_message.h"
#include "common/log/logger.h"
#include "presentation_layer/codec/message_codec.h"
#include "presentation_layer/router/web_router.h"
#include "nlohmann/json.hpp"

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

    // 3) 整件检测流程：投递一次 dryRun 请求（不等真实时长）
    //    dryRun=true 时送料/退料/拍照间隔全部归零，只验证调用链是否连通。
    {
        nlohmann::json inspectPayload;
        inspectPayload["workpieceId"] = "SELFTEST-001";
        inspectPayload["dryRun"]      = true;

        BusinessMessage inspectMsg =
            MessageCodec::makeEvent("cmd.inspect.start", "selftest", inspectPayload);

        if (!hall.handle(inspectMsg))
        {
            LOG_WARN("自检: 检测流程未接受请求（无硬件时可能缺少传输带或相机，属预期）");
        }

        // 检测流程跑在工作线程上，留一小段时间让它把链路走完再退出
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }

    // 4) 下行：模拟一次 HTTP 调用，验证路由与响应序列化
    WebRouter::HttpResponse response =
        router.handle("POST", "/api/device/capture", raw);

    LOG_INFO("自检 WebRouter: code=%d body=%s", response.code, response.body.c_str());

    // 这一步验的是"路由是否通、响应能否序列化"，不是验硬件。
    // 无硬件的回归环境（WSL）相机打不开，设备层会如实返回失败码，
    // 因此不要求 200，只要求响应是带 ok 字段的合法 JSON。
    if (response.code != 200)
    {
        LOG_WARN("自检: 设备拍照返回 code=%d（无硬件环境属预期）", response.code);
    }

    bool wellFormed = false;
    try
    {
        const nlohmann::json body = nlohmann::json::parse(response.body);
        wellFormed = body.is_object() && body.find("ok") != body.end();
    }
    catch (...)
    {
        wellFormed = false;
    }

    if (!wellFormed)
    {
        LOG_ERROR("自检失败: 路由响应不是合法 JSON 或缺少 ok 字段");
        return 4;
    }

    LOG_INFO("---- 自检通过 ----");
    return 0;
}

} // namespace check
