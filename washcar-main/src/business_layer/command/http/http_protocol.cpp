#include "business_layer/command/http/http_protocol.h"

#include <nlohmann/json.hpp>
#include <sstream>

namespace http_protocol {

bool parseRequest(const std::string& raw, HttpRequest& request) {
    size_t lineEnd = raw.find("\r\n");
    if (lineEnd == std::string::npos) return false;

    std::istringstream line(raw.substr(0, lineEnd));
    std::string target;
    line >> request.method >> target;
    if (request.method.empty() || target.empty()) return false;

    const size_t queryPos = target.find('?');
    if (queryPos == std::string::npos) {
        request.path = target;
    } else {
        request.path = target.substr(0, queryPos);
        request.query = target.substr(queryPos + 1);
    }

    const size_t bodyPos = raw.find("\r\n\r\n");
    if (bodyPos == std::string::npos) return false;
    request.body = raw.substr(bodyPos + 4);

    const size_t cookiePos = raw.find("\r\nCookie:");
    if (cookiePos != std::string::npos) {
        const size_t valueStart = cookiePos + 9;
        size_t valueEnd = raw.find("\r\n", valueStart);
        if (valueEnd == std::string::npos) valueEnd = raw.size();
        request.cookie = raw.substr(valueStart, valueEnd - valueStart);
        while (!request.cookie.empty() && request.cookie.front() == ' ') {
            request.cookie.erase(request.cookie.begin());
        }
    }
    return true;
}

bool validateJsonBody(const std::string& method, const std::string& body) {
    if (method != "POST") return false;
    try {
        nlohmann::json parsed = nlohmann::json::parse(body);
        (void)parsed;
    } catch (...) {
        return false;
    }
    return true;
}

std::string reasonPhrase(int statusCode) {
    switch (statusCode) {
        case 200: return "OK";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 409: return "Conflict";
        case 422: return "Unprocessable Entity";
        case 423: return "Locked";
        case 429: return "Too Many Requests";
        case 500: return "Internal Server Error";
        case 502: return "Bad Gateway";
        case 503: return "Service Unavailable";
        default:  return "Unknown";
    }
}

std::string buildResponse(int statusCode, const std::string& body,
                          const std::string& contentType, bool allowCors,
                          const std::vector<std::string>& headers) {
    std::ostringstream response;
    response << "HTTP/1.1 " << statusCode << " " << reasonPhrase(statusCode) << "\r\n";
    response << "Content-Type: " << contentType << "\r\n";
    response << "Content-Length: " << body.size() << "\r\n";
    response << "Connection: close\r\n";
    response << "Cache-Control: no-store\r\n";
    response << "X-Content-Type-Options: nosniff\r\n";
    response << "X-Frame-Options: DENY\r\n";
    if (allowCors) {
        response << "Access-Control-Allow-Origin: *\r\n";
        response << "Access-Control-Allow-Methods: POST, GET, OPTIONS\r\n";
        response << "Access-Control-Allow-Headers: Content-Type\r\n";
    }
    for (const auto& header : headers) response << header << "\r\n";
    response << "\r\n";
    response << body;
    return response.str();
}

}  // namespace http_protocol
