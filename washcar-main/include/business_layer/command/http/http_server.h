#pragma once

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "business_layer/command/http/http_types.h"

// =============================================================================
// HTTP 服务端(传输层)
//
// 从 presentation_layer 的 WebService 搬来, 对应 mqtt/mqtt_service 的位置:
//   · 只做 socket / accept / 每连接线程 / 收发 / 关连接
//   · 报文解析交给 http_protocol, 静态资源交给 http_static
//   · 业务路由只认 IHttpHandler, 不认识"命令""配置"这些概念
//
// 归属为什么在业务层: 它是命令服务对外的一面(云端走 MQTT, 本地走 HTTP),
// 和 mqtt/ 对称。接入层的 controller 实现 IHttpHandler, 依赖方向仍是 接入层 -> 业务层。
// =============================================================================
class HttpServer {
public:
    HttpServer(const std::string& ip, short port, IHttpHandler& handler,
               const std::string& webRoot = "");
    ~HttpServer();

    bool start();
    // 起不来就抛: 启动序列里不必写 if(!start())
    void startOrThrow();
    void stop();
    bool isRunning() const;

    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;
    HttpServer(HttpServer&&) = delete;
    HttpServer& operator=(HttpServer&&) = delete;

private:
    // ================= 生命周期 =================
    bool initializeServerSocket();
    bool configureSocket();
    bool bindSocket();
    bool startListening();
    void acceptLoop();
    void handleClient(int clientFd);      // 异常边界在这一层
    void handleClientImpl(int clientFd);  // handleClient 的正常流程

    // ================= 收发 =================
    bool receiveRequest(int clientFd, std::string& raw);  // 处理分包与超时
    void respond(int clientFd, int statusCode, const std::string& body,
                 const std::string& contentType = "application/json; charset=utf-8",
                 bool allowCors = true,
                 const std::vector<std::string>& headers = {});
    void sendAll(int clientFd, const std::string& data);
    void closeConnection(int clientFd);

    std::string m_bindIp;
    short m_port;
    std::string m_webRoot;
    IHttpHandler& m_handler;

    int m_serverFd{-1};
    std::thread m_acceptThread;
    std::atomic<bool> m_running{false};

    // 活跃连接计数守卫: 连接进来加一, 退出减一。
    // 加一在 acceptLoop 里做(跟上限判断合成一次原子操作), 这里只负责减。
    struct ConnectionGuard {
        explicit ConnectionGuard(std::atomic<int>& counter) : m_counter(counter) {}
        ~ConnectionGuard() { --m_counter; }
        ConnectionGuard(const ConnectionGuard&) = delete;
        ConnectionGuard& operator=(const ConnectionGuard&) = delete;

        std::atomic<int>& m_counter;
    };

    // 当前活跃连接数。配置台和 PLC 采集、MQTT 收发在同一个进程里,
    // 每条连接一个 detached 线程又不设上限, 几百条慢连接就能把线程占满,
    // 洗车控制跟着卡住。
    std::atomic<int> m_activeConnections{0};
};
