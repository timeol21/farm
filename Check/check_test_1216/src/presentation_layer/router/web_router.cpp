#include "presentation_layer/router/web_router.h"

#include "business_layer/hall_service.h"
#include "common/log/logger.h"
#include "presentation_layer/codec/message_codec.h"

namespace check
{

namespace
{
std::string jsonError(const std::string& reason)
{
    nlohmann::json root;
    root["ok"]     = false;
    root["reason"] = reason;
    return root.dump();
}
} // namespace

WebRouter::WebRouter(HallService& hall) : hall_(hall)
{
}

std::string WebRouter::routeType(const std::string& method, const std::string& path)
{
    // 简化路由表；后续按真实接口扩充
    if (path == "/api/device/control" && method == "POST")
    {
        return "cmd.device.control";
    }
    if (path == "/api/device/capture" && method == "POST")
    {
        return "cmd.device.capture";
    }
    if (path == "/api/inspect/start" && method == "POST")
    {
        return "cmd.inspect.start";
    }
    return std::string();
}

WebRouter::HttpResponse WebRouter::handle(const std::string& method,
                                          const std::string& path,
                                          const std::string& body)
{
    HttpResponse response;

    const std::string type = routeType(method, path);
    if (type.empty())
    {
        response.code = 404;
        response.body = jsonError("route not found: " + path);
        return response;
    }

    BusinessMessage message;
    if (!body.empty())
    {
        if (!MessageCodec::decode(body, message))
        {
            response.code = 400;
            response.body = jsonError("bad json body");
            return response;
        }
    }

    message.type   = type;
    message.source = "web";

    const bool ok = hall_.handle(message);

    nlohmann::json root;
    root["ok"]        = ok;
    root["type"]      = type;
    root["requestId"] = message.requestId;

    response.code = ok ? 200 : 500;
    response.body = root.dump();
    return response;
}

bool WebRouter::bridge(void* ctx,
                       const std::string& method,
                       const std::string& path,
                       const std::string& body,
                       std::string& response)
{
    if (ctx == nullptr)
    {
        return false;
    }

    WebRouter* router = static_cast<WebRouter*>(ctx);
    HttpResponse result = router->handle(method, path, body);
    response = result.body;
    return result.code == 200;
}

} // namespace check
