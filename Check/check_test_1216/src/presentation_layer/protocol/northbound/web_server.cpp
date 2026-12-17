#include "presentation_layer/protocol/northbound/web_server.h"

#include "common/log/logger.h"

namespace check
{

WebServer::WebServer(unsigned short port) : port_(port)
{
}

void WebServer::setRequestHandler(
    bool (*handler)(void*, const std::string&, const std::string&,
                    const std::string&, std::string&),
    void* ctx)
{
    handler_    = handler;
    handlerCtx_ = ctx;
}

bool WebServer::start()
{
    // [STUB] 真实实现：socket + bind + listen + epoll 线程池
    LOG_INFO("[STUB] WebServer::start port=%u", (unsigned)port_);
    running_ = true;
    return true;
}

void WebServer::stop()
{
    if (!running_)
    {
        return;
    }
    LOG_INFO("[STUB] WebServer::stop");
    running_ = false;
}

} // namespace check
