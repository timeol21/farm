#pragma once

#include <string>

// =============================================================================
// 配置台静态页(只负责"找到并读出文件", 不碰 socket)
//
// 从原来的 WebService::serveStatic 拆出来。分成"取内容"和"发送"两步的原因:
//   原实现里 serveStatic 自己 send + close, 回到 handleClient 又被 close 一次 ——
//   对同一个 fd 关闭两遍, 中间若被别的线程复用就成了误关他人连接。
//   现在这里只返回内容, 由 http_server 统一发送并关闭一次。
// =============================================================================

namespace http_static {

struct File {
    std::string body;
    std::string contentType;
};

// 命中并成功读出静态文件 -> true 且填充 out;
// 否则 false(调用方继续走业务路由, 或回 404)。
// 只允许 webRoot 下的普通文件: 拒绝 .. / 反斜杠 / 白名单外字符 / 超过大小上限。
bool load(const std::string& webRoot, const std::string& path, File& out);

}  // namespace http_static
