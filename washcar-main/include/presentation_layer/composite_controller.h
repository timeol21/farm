#pragma once

#include "business_layer/command/http/http_types.h"

// 把命令 API 和配置台 API 挂在同一个 8080 端口上。
// /api/* 走配置台;其余路径保持原来的命令入口。
class CompositeController : public IHttpHandler {
public:
    CompositeController(IHttpHandler& command, IHttpHandler& config)
        : m_command(command), m_config(config) {}

    HttpResponse handle(const HttpRequest& request) override {
        if (request.path.rfind("/api/", 0) == 0) return m_config.handle(request);
        return m_command.handle(request);
    }

private:
    IHttpHandler& m_command;
    IHttpHandler& m_config;
};
