#pragma once

class ILobbyService;
class MqttService;

#include "business_layer/command/command_object.h"
#include "data_layer/command/command_dao.h"
#include "common/config/config_settings.h"

#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

// =============================================================================
// 协议无关的命令请求
//
// 接入层(HTTP/MQTT)只负责"把报文和定位信息填进来", 不解释字段含义:
//   · action 是协议动作键: MQTT 是端点 key("command"/"read"/"reboot"),
//     HTTP 是路径动作("washcar/start")
//   · payload 保持原始 JSON 字符串 —— 解析是命令服务的职责
//   · productId/deviceNum 是协议定位字段(HTTP 来自路径, MQTT 由通道填)
// =============================================================================
struct CommandRequest {
    Channel channel = Channel::Mqtt;   // 决定回执走哪条通道, 也决定 reqSource
    std::string action;
    std::string payload;
    std::string productId;
    std::string deviceNum;
};

// =============================================================================
// 命令执行结果(命令服务 -> 接入层)
//   HTTP 适配器据此拼回执与状态码; MQTT 侧的回执由命令服务自己发。
// =============================================================================
struct CommandOutcome {
    bool ok = false;
    int  code = 0;                          // ErrorCode::Code 的整数值
    std::string message;
    std::string boxNo;
    std::optional<WashCarOperationResult> washcar;   // 洗车类命令的完整结果
    std::unordered_map<std::string, int> points;     // read 回执用
};

// 命令服务: 盒子的对外接口总口(云端 MQTT + 本地 HTTP)。
//   收: 报文 -> 解析 -> 造命令对象 -> 大厅执行业务 -> 出回执
//   发: 业务只给"端点 + 报文", 主题由这里按 config.json 生成
class ICommandService {
public:
    virtual ~ICommandService() = default;

    // ===== 收 =====
    // 统一入口: 报文解析、命令构造、业务执行都在这里。接入层只把报文和定位信息交过来。
    virtual CommandOutcome dispatch(const CommandRequest& request, ILobbyService& lobby) = 0;

    // MQTT 通道的便捷入口(主题反查端点后转给 dispatch)
    virtual void receive(ILobbyService& lobby, const std::string& topic, const std::string& payload) = 0;

    // ===== 发 =====
    virtual bool send(const Command::Message& message) = 0;
    virtual bool sendReport(Command::Endpoint endpoint, const std::string& payload,
                            MessageBuffer::MessageType type) = 0;

    // ===== 台账 / 状态 =====
    virtual void recordCommand(Command::Type type, const std::string& deviceId) = 0;
    virtual bool isMqttConnected() const = 0;
    virtual std::vector<std::string> subscriptionTopics() const = 0;
};

class CommandService : public ICommandService {
public:
    // 主题/盒号/plcId/点位表由装配点注入。命令对象只借用它的指针,生命期由这里保证。
    CommandService(ICommandDao& commandDao, const cfg::CommandSettings& settings);
    ~CommandService() override = default;

    // 生产: 注入 MQTT 传输; 测试: 用 setSenderForTest 记录报文。
    // 不再单独定义通道接口 —— 传输只是这个服务的一个可替换出口。
    void attachMqtt(MqttService& mqtt);
    void setSenderForTest(std::function<void(const Command::Message&)> sender);

    void receive(ILobbyService& lobby, const std::string& topic, const std::string& payload) override;

    bool send(const Command::Message& message) override;
    bool sendReport(Command::Endpoint endpoint, const std::string& payload,
                    MessageBuffer::MessageType type) override;

    void recordCommand(Command::Type type, const std::string& deviceId) override;

    bool isMqttConnected() const override;
    std::vector<std::string> subscriptionTopics() const override;

    CommandOutcome dispatch(const CommandRequest& request, ILobbyService& lobby) override;

private:
    // 请求端点 -> 回执端点(READ 回 readdata, 其余回 commandreply)
    static Command::Endpoint replyEndpointOf(Command::Endpoint requestEndpoint);
    // 失败回执(不认识的主题/命令、报文非法都在这里回)
    void sendFailure(Command::Endpoint requestEndpoint, const std::string& message, int code);
    bool publish(const Command::Message& message);
    // Command::Result -> CommandOutcome(协议无关)
    static CommandOutcome toOutcome(const Command::Result& result);

    cfg::CommandSettings m_settings;
    ICommandDao& m_commandDao;
    MqttService* m_mqtt = nullptr;
    std::function<void(const Command::Message&)> m_sender;
};
