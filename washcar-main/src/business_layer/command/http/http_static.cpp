#include "business_layer/command/http/http_static.h"

#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>

// 静态页单个文件的上限。web/admin 下就三个几十 KB 的文件,
// 但要是有人请求了一个大文件, 整份读进内存会把 4GB 的盒子吃光。
static constexpr std::uintmax_t kMaxStaticFileBytes = 4 * 1024 * 1024;

static std::string mimeTypeFor(const std::string& path) {
    const size_t dot = path.find_last_of('.');
    const std::string ext = dot == std::string::npos ? "" : path.substr(dot);
    if (ext == ".html" || ext == ".htm") return "text/html; charset=utf-8";
    if (ext == ".css") return "text/css; charset=utf-8";
    if (ext == ".js") return "application/javascript; charset=utf-8";
    if (ext == ".json") return "application/json; charset=utf-8";
    if (ext == ".svg") return "image/svg+xml";
    if (ext == ".png") return "image/png";
    if (ext == ".ico") return "image/x-icon";
    if (ext == ".woff2") return "font/woff2";
    return "application/octet-stream";
}

namespace http_static {

bool load(const std::string& webRoot, const std::string& path, File& out) {
    if (webRoot.empty()) return false;

    std::string rel = path;
    if (rel == "/" || rel == "/admin" || rel == "/admin/") {
        rel = "/index.html";
    } else if (rel.rfind("/admin/", 0) == 0) {
        rel = rel.substr(6);
    }
    if (rel.empty() || rel[0] != '/') return false;
    if (rel.find("..") != std::string::npos || rel.find('\\') != std::string::npos) return false;
    for (unsigned char c : rel) {
        if (!(std::isalnum(c) || c == '/' || c == '.' || c == '_' || c == '-')) return false;
    }

    const std::filesystem::path full = std::filesystem::path(webRoot) / rel.substr(1);
    // 读之前先看大小: 整个文件读进内存, 大文件能把 4GB 的盒子吃光,
    // 连带 PLC 采集和 MQTT 一起卡住。
    std::error_code sizeEc;
    const std::uintmax_t fileSize = std::filesystem::file_size(full, sizeEc);
    if (sizeEc || fileSize > kMaxStaticFileBytes) return false;

    std::ifstream in(full, std::ios::binary);
    if (!in.is_open()) return false;
    std::ostringstream ss;
    ss << in.rdbuf();

    out.body = ss.str();
    out.contentType = mimeTypeFor(rel);
    return true;
}

}  // namespace http_static
