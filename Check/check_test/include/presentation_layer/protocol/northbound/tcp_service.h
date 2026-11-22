#ifndef CHECK_PROTOCOL_NORTHBOUND_TCP_SERVICE_H
#define CHECK_PROTOCOL_NORTHBOUND_TCP_SERVICE_H

#include <string>

#include "common/buffer/buffer.h"

namespace check
{

/*
    表现层 · 协议解析（北向） TCP 服务
    职责：适配私有 TCP 云端协议，逻辑与 MQTT 一致（双缓冲 + 异步收发）。
    当前阶段：桩实现。
*/
class TcpService
{
public:
    explicit TcpService(unsigned short listenPort = 9000);

    bool start();
    void stop();
    bool running() const { return running_; }

    MessageQueue& recvQueue() { return recvQueue_; }
    MessageQueue& sendQueue() { return sendQueue_; }

private:
    unsigned short listenPort_;
    MessageQueue   recvQueue_;
    MessageQueue   sendQueue_;
    bool           running_ = false;
};

} // namespace check

#endif // CHECK_PROTOCOL_NORTHBOUND_TCP_SERVICE_H
