#ifndef CHECK_PROTOCOL_NORTHBOUND_MQTT_SERVICE_H
#define CHECK_PROTOCOL_NORTHBOUND_MQTT_SERVICE_H

#include <string>

#include "common/buffer/buffer.h"

namespace check
{

/*
    表现层 · 协议解析（北向） MQTT 服务
    职责：维持云端长连接，内置独立收发队列（接收队列 / 发送队列），
          异步线程统一收发。云端下行数据入接收队列，上行数据入发送队列。
    当前阶段：桩实现（不建连），队列已就绪。
*/
class MqttService
{
public:
    MqttService();

    bool connect(const std::string& broker, int port, const std::string& clientId);
    void disconnect();
    bool connected() const { return connected_; }

    // 上行：业务/表现层写入发送队列
    bool publish(const std::string& topic, const std::string& payload);

    // 下行：表现层从此队列取数据
    MessageQueue& recvQueue() { return recvQueue_; }
    MessageQueue& sendQueue() { return sendQueue_; }

private:
    MessageQueue recvQueue_;
    MessageQueue sendQueue_;
    bool         connected_ = false;
    std::string  broker_;
    std::string  clientId_;
};

} // namespace check

#endif // CHECK_PROTOCOL_NORTHBOUND_MQTT_SERVICE_H
