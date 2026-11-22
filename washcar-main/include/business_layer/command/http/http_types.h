#pragma once

#include <string>
#include <vector>

// =============================================================================
// HTTP 接入的类型契约
//
// 三个东西合在一个头文件里是有意的:
//   HttpRequest / HttpResponse 是纯数据, IHttpHandler 是它们的唯一使用者。
//   拆成三个文件后每个都只有十几行, 读一次要跳三次, 得不偿失。
//
// 归属: 业务层的 command/http/。
//   HTTP 服务端(传输 + 报文)和 mqtt/ 平级, 都属于命令服务对外的一面;
//   接入层的 controller 实现 IHttpHandler, 依赖方向仍是 接入层 -> 业务层。
// =============================================================================

// 一次 HTTP 请求的最小上下文。
// 控制器需要 Cookie(登录态)和客户端 IP(审计), 所以不能只传 path/body。
struct HttpRequest {
    std::string method;
    std::string path;
    std::string query;
    std::string body;
    std::string cookie;
    std::string clientIp;
};

struct HttpResponse {
    int status = 200;
    std::string body;
    std::string contentType = "application/json; charset=utf-8";
    bool allowCors = true;
    std::vector<std::string> headers;
};

// HTTP 入口端口: 服务端只认这个接口, 不关心"谁在处理、怎么路由"。
class IHttpHandler {
public:
    virtual ~IHttpHandler() = default;

    // 唯一的 HTTP 入口。路径、方法、头、正文都在 request 里。
    virtual HttpResponse handle(const HttpRequest& request) = 0;
};
