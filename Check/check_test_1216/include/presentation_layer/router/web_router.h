#ifndef CHECK_PRESENTATION_WEB_ROUTER_H
#define CHECK_PRESENTATION_WEB_ROUTER_H

#include <string>

#include "common/contract/business_message.h"

namespace check
{

class HallService;

/*
    表现层 · Web 路由
    职责：按请求路径/方法把 HTTP 请求转成业务消息，交给大厅；
          把业务结果序列化为 HTTP 响应。
    约束：只做协议与业务的适配，不写业务逻辑。
*/
class WebRouter
{
public:
    struct HttpResponse
    {
        int         code = 200;
        std::string contentType = "application/json";
        std::string body;
    };

    explicit WebRouter(HallService& hall);

    HttpResponse handle(const std::string& method,
                        const std::string& path,
                        const std::string& body);

    // 供协议通道回调使用的静态桥接
    static bool bridge(void* ctx,
                       const std::string& method,
                       const std::string& path,
                       const std::string& body,
                       std::string& response);

private:
    // 路径 → 业务消息类型
    static std::string routeType(const std::string& method, const std::string& path);

    HallService& hall_;
};

} // namespace check

#endif // CHECK_PRESENTATION_WEB_ROUTER_H
