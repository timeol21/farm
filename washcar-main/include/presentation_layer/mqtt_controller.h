#pragma once

class ICommandService;
class ILobbyService;

#include "business_layer/command/mqtt/mqtt_service.h"

// MQTT 接入适配器(接入层)。只做"主题+payload -> 命令服务"的翻译;
// 协议编解码、连接管理、离线补发仍在业务层的 MqttService / MessageBuffer,
// 归属见《盒子第一稿》第 12/13 条"命令服务封装 mqtt 连接、封装 Mqtt 协议"。

#include <string>
#include <vector>

// MQTT 入口适配器: 只把"主题 + payload"转给命令服务。
// 解析、造命令、执行业务、回执、订阅主题全部在命令服务里, 这里不再有 if-else 路由。
class MQTTController : public IMqttHandler {
public:
    MQTTController(ICommandService& commandService, ILobbyService& lobby);

    ~MQTTController() = default;

    void handleMqtt(const std::string& topic, const std::string& payload) override;

    std::vector<std::string> subscriptionTopics() const override;

private:
    ICommandService& m_commandService;
    ILobbyService& m_lobby;
};
