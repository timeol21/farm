#ifndef CHECK_PROTOCOL_NORTHBOUND_WEB_SERVER_H
#define CHECK_PROTOCOL_NORTHBOUND_WEB_SERVER_H

#include <string>

#include "common/buffer/buffer.h"

namespace check
{

class HallService;

/*
    表现层 · 协议解析（北向） Web 服务
    职责：接收外部 HTTP 请求，按请求方式/路径分发，同步交给同层的 router 处理。
    约束：本模块只做连接管理与原始报文收发，不做业务解析。
    当前阶段：桩实现（不监听端口），仅保留接口与调用链。
*/
class WebServer
{
public:
    explicit WebServer(unsigned short port = 8080);

    // 路由入口（由 PresentationLayer 注入，避免通道反向依赖业务层）
    void setRequestHandler(bool (*handler)(void* ctx, const std::string& method,
                                           const std::string& path,
                                           const std::string& body,
                                           std::string& response),
                           void* ctx);

    bool start();
    void stop();
    bool running() const { return running_; }
    unsigned short port() const { return port_; }

private:
    unsigned short port_;
    bool           running_ = false;

    bool (*handler_)(void*, const std::string&, const std::string&,
                     const std::string&, std::string&) = nullptr;
    void* handlerCtx_ = nullptr;
};

} // namespace check

#endif // CHECK_PROTOCOL_NORTHBOUND_WEB_SERVER_H
