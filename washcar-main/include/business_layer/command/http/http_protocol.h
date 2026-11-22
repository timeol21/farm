#pragma once

#include <string>
#include <vector>

#include "business_layer/command/http/http_types.h"

// =============================================================================
// HTTP 报文编解码(纯函数, 不碰 socket)
//
// 从原来的 WebService 里拆出来, 对应 mqtt/protocol 的位置:
// 那一层管"字节流 <-> 报文", 这一层管"字节流 <-> HttpRequest/HttpResponse"。
// 收发仍由 http_server 负责, 这样协议可以单独测。
// =============================================================================

namespace http_protocol {

// 解析请求行 / 头 / 正文。失败返回 false, 调用方回 400。
bool parseRequest(const std::string& raw, HttpRequest& request);

// POST 的 body 必须是合法 JSON; 其它方法一律 false。
bool validateJsonBody(const std::string& method, const std::string& body);

// 状态码 -> reason phrase(RFC 7230 §3.1.2 要求与状态码匹配)。
std::string reasonPhrase(int statusCode);

// 序列化成完整响应报文(状态行 + 头 + 正文)。
std::string buildResponse(int statusCode, const std::string& body,
                          const std::string& contentType, bool allowCors,
                          const std::vector<std::string>& headers);

}  // namespace http_protocol
