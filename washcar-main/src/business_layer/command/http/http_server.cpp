#include "business_layer/command/http/http_server.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cctype>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <sstream>

#include "business_layer/command/http/http_protocol.h"
#include "business_layer/command/http/http_static.h"

// 并发连接上限。配置台是常驻进程, 同一进程还跑着 PLC 采集和 MQTT 收发,
// 每条连接一个 detached 线程又不设上限的话, 几百条慢连接就能把线程占满,
// 连带影响洗车控制。
static constexpr int kMaxConcurrentConnections = 32;

HttpServer::HttpServer(const std::string& ip, short port, IHttpHandler& handler,
                       const std::string& webRoot)
    : m_bindIp(ip.empty() ? "0.0.0.0" : ip),
      m_port(port <= 0 ? 8080 : port),
      m_webRoot(webRoot),
      m_handler(handler) {}

HttpServer::~HttpServer() {
    stop();
}

bool HttpServer::start() {
    if (m_running) return true;
    if (!initializeServerSocket()) return false;

    m_running = true;
    m_acceptThread = std::thread(&HttpServer::acceptLoop, this);
    return true;
}

void HttpServer::startOrThrow() {
    if (!start()) throw std::runtime_error(">>> 错误:HTTP 服务启动失败");
}

void HttpServer::stop() {
    if (!m_running) return;

    m_running = false;

    if (m_serverFd != -1) {
        shutdown(m_serverFd, SHUT_RDWR);
        close(m_serverFd);
        m_serverFd = -1;
    }

    if (m_acceptThread.joinable()) {
        m_acceptThread.join();
    }
}

bool HttpServer::isRunning() const {
    return m_running;
}

bool HttpServer::initializeServerSocket() {
    m_serverFd = socket(AF_INET, SOCK_STREAM, 0);
    if (m_serverFd < 0) return false;
    if (!configureSocket()) return false;
    if (!bindSocket()) return false;
    if (!startListening()) return false;
    return true;
}

bool HttpServer::configureSocket() {
    int opt = 1;
    return setsockopt(m_serverFd, SOL_SOCKET, SO_REUSEADDR | SO_REUSEPORT, &opt, sizeof(opt)) == 0;
}

bool HttpServer::bindSocket() {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(m_port);

    if (m_bindIp == "0.0.0.0") addr.sin_addr.s_addr = INADDR_ANY;
    else if (inet_pton(AF_INET, m_bindIp.c_str(), &addr.sin_addr) <= 0) return false;

    return bind(m_serverFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
}

bool HttpServer::startListening() {
    return listen(m_serverFd, SOMAXCONN) == 0;
}

void HttpServer::acceptLoop() {
    while (m_running) {
        sockaddr_in clientAddr{};
        socklen_t len = sizeof(clientAddr);

        int clientFd = accept(m_serverFd, reinterpret_cast<sockaddr*>(&clientAddr), &len);

        if (clientFd < 0) {
            if (m_running) continue;
            break;
        }

        // 连接数超上限直接拒掉: 不能再 fork 线程, 否则并发会被拉爆。
        // fetch_add 一次做完"判断 + 占位", 避免多个 accept 之间抢跑超限。
        if (m_activeConnections.fetch_add(1) + 1 > kMaxConcurrentConnections) {
            m_activeConnections.fetch_sub(1);
            respond(clientFd, 503, R"({"error":"Too many connections"})");
            closeConnection(clientFd);
            continue;
        }
        try {
            std::thread(&HttpServer::handleClient, this, clientFd).detach();
        } catch (const std::exception&) {
            m_activeConnections.fetch_sub(1);
            closeConnection(clientFd);
            continue;
        }
    }
}

void HttpServer::handleClient(int clientFd) {
    ConnectionGuard guard(m_activeConnections);
    try {
        handleClientImpl(clientFd);
    } catch (const std::exception& e) {
        // 异常必须在这里兜住: 工作线程里未捕获的异常 = std::terminate,
        // 整个盒子进程(PLC 采集 + 云端链路 + 正在进行的洗车)一起断。
        // 控制器出一个错不该让整台机器停机。
        std::cerr << "[Http] request handler failed: " << e.what() << std::endl;
        respond(clientFd, 500, R"({"error":"Internal error"})");
    } catch (...) {
        std::cerr << "[Http] request handler failed: unknown error" << std::endl;
        respond(clientFd, 500, R"({"error":"Internal error"})");
    }
    closeConnection(clientFd);
}

void HttpServer::handleClientImpl(int clientFd) {
    std::string raw;
    if (!receiveRequest(clientFd, raw)) {
        respond(clientFd, 400, R"({"error":"Invalid Request"})");
        return;
    }

    HttpRequest request;
    if (!http_protocol::parseRequest(raw, request)) {
        respond(clientFd, 400, R"({"error":"Parse Failed"})");
        return;
    }

    sockaddr_in peer{};
    socklen_t peerLen = sizeof(peer);
    if (getpeername(clientFd, reinterpret_cast<sockaddr*>(&peer), &peerLen) == 0) {
        char ip[INET_ADDRSTRLEN] = {0};
        if (inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip))) request.clientIp = ip;
    }

    if (request.method == "OPTIONS") {
        respond(clientFd, 204, "");
        return;
    }

    if (request.method == "GET" || request.method == "HEAD") {
        if (request.path == "/api/health") {
            respond(clientFd, 200, R"({"ok":true,"service":"washcar-config"})");
            return;
        }
        http_static::File file;
        if (http_static::load(m_webRoot, request.path, file)) {
            respond(clientFd, 200, file.body, file.contentType, false);
            return;
        }
        respond(clientFd, 404, R"({"error":"Not found"})", "application/json; charset=utf-8", false);
        return;
    }

    if (request.method != "POST") {
        respond(clientFd, 405, R"({"error":"Method Not Allowed"})",
                "application/json; charset=utf-8", false);
        return;
    }

    if (!http_protocol::validateJsonBody(request.method, request.body)) {
        respond(clientFd, 400, R"({"error":"Invalid JSON body"})",
                "application/json; charset=utf-8", false);
        return;
    }

    HttpResponse response = m_handler.handle(request);
    respond(clientFd, response.status, response.body, response.contentType,
            response.allowCors, response.headers);
}

bool HttpServer::receiveRequest(int clientFd, std::string& request) {
    constexpr size_t kBufferSize = 8192;
    char buffer[kBufferSize];
    request.clear();

    timeval tv{10, 0};
    setsockopt(clientFd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    while (true) {
        ssize_t bytes = recv(clientFd, buffer, kBufferSize - 1, 0);
        if (bytes <= 0) {
            if (request.empty()) return false;
            break;
        }
        buffer[bytes] = '\0';
        request.append(buffer, static_cast<size_t>(bytes));

        size_t headerEnd = request.find("\r\n\r\n");
        if (headerEnd == std::string::npos) {
            if (request.size() > 64 * 1024) return false;
            continue;
        }

        size_t clPos = request.find("Content-Length:");
        if (clPos == std::string::npos || clPos > headerEnd) break;

        size_t clValStart = request.find_first_of("0123456789", clPos);
        if (clValStart == std::string::npos || clValStart > headerEnd) break;
        size_t clValEnd = clValStart;
        while (clValEnd < request.size() &&
               std::isdigit(static_cast<unsigned char>(request[clValEnd]))) {
            clValEnd++;
        }
        long contentLength = 0;
        try {
            contentLength = std::stol(request.substr(clValStart, clValEnd - clValStart));
        } catch (...) {
            return false;
        }
        if (contentLength < 0 || contentLength > 2 * 1024 * 1024) return false;

        size_t bodyHave = request.size() - (headerEnd + 4);
        while (bodyHave < static_cast<size_t>(contentLength)) {
            ssize_t more = recv(clientFd, buffer, kBufferSize - 1, 0);
            if (more <= 0) break;
            buffer[more] = '\0';
            request.append(buffer, static_cast<size_t>(more));
            bodyHave += static_cast<size_t>(more);
        }
        break;
    }

    return !request.empty();
}

void HttpServer::respond(int clientFd, int statusCode, const std::string& body,
                         const std::string& contentType, bool allowCors,
                         const std::vector<std::string>& headers) {
    sendAll(clientFd, http_protocol::buildResponse(statusCode, body, contentType, allowCors, headers));
}

void HttpServer::sendAll(int clientFd, const std::string& data) {
    size_t sent = 0;
    while (sent < data.size()) {
        ssize_t n = send(clientFd, data.data() + sent, data.size() - sent, 0);
        if (n <= 0) break;
        sent += static_cast<size_t>(n);
    }
}

void HttpServer::closeConnection(int clientFd) {
    shutdown(clientFd, SHUT_RDWR);
    close(clientFd);
}
