#include "presentation_layer/protocol/northbound/mqtt_service.h"

#include "common/log/logger.h"

namespace check
{

MqttService::MqttService() : recvQueue_(512), sendQueue_(512)
{
}

bool MqttService::connect(const std::string& broker, int port, const std::string& clientId)
{
    // [STUB] 真实实现：MQTT 客户端库建连 + 收发线程
    LOG_INFO("[STUB] MqttService::connect broker=%s:%d clientId=%s",
             broker.c_str(), port, clientId.c_str());

    broker_    = broker;
    clientId_  = clientId;
    connected_ = true;
    return true;
}

void MqttService::disconnect()
{
    if (!connected_)
    {
        return;
    }
    LOG_INFO("[STUB] MqttService::disconnect");
    connected_ = false;
}

bool MqttService::publish(const std::string& topic, const std::string& payload)
{
    if (!connected_)
    {
        LOG_WARN("MqttService::publish 未连接，丢弃 topic=%s", topic.c_str());
        return false;
    }

    std::string packet = topic + "|" + payload;
    return sendQueue_.push(packet);
}

} // namespace check
