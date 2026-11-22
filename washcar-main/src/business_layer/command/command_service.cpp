#include "business_layer/command/command_service.h"

#include "business_layer/command/mqtt/mqtt_service.h"
#include "business_layer/command/mqtt/topic_resolver.h"
#include "business_layer/lobby/lobby_service.h"
#include "common/log/log_manager.h"
#include "common/log/trace_context.h"

#include <ctime>

CommandService::CommandService(ICommandDao& commandDao,
                               const cfg::CommandSettings& settings)
    : m_settings(settings), m_commandDao(commandDao) {}

void CommandService::attachMqtt(MqttService& mqtt) {
    m_mqtt = &mqtt;
    LOG_INFO("[CommandService] 上行通道已注入(MQTT)");
}

void CommandService::setSenderForTest(std::function<void(const Command::Message&)> sender) {
    m_sender = std::move(sender);
}

// ==================== 收 ====================

CommandOutcome CommandService::toOutcome(const Command::Result& result) {
    CommandOutcome outcome;
    outcome.ok = result.ok;
    outcome.code = result.code;
    outcome.message = result.message;
    outcome.boxNo = result.boxNo;
    outcome.points = result.points;
    outcome.washcar = result.washcar;
    return outcome;
}

CommandOutcome CommandService::dispatch(const CommandRequest& request, ILobbyService& lobby) {
    CommandOutcome outcome;
    // 只有 MQTT 通道需要命令服务自己把回执发出去; HTTP 的回执由适配器按协议拼。
    const bool replyViaMqtt = (request.channel == Channel::Mqtt);

    // 端点只对 MQTT 有意义(决定回执发到哪个 topic); HTTP 的 action 不映射到端点。
    // 认不出端点不代表是坏请求 —— 它可能是 "washcar/start" 这类路径动作, 交给 createForAction。
    Command::Endpoint endpoint = Command::Endpoint::COMMAND;
    const bool hasEndpoint = Command::fromKey(request.action, endpoint);
    if (hasEndpoint && endpoint != Command::Endpoint::COMMAND &&
        endpoint != Command::Endpoint::READ && endpoint != Command::Endpoint::REBOOT) {
        LOG_WARNING("[CommandService] 上行端点不应接收消息, action=" + request.action);
        outcome.code = 400;
        outcome.message = "unsupported command";
        return outcome;
    }
    if (request.payload.empty()) {
        LOG_WARNING("[CommandService] 收到空 payload, action=" + request.action);
        return outcome;
    }

    // 一次云端命令的追踪 id, 下游大厅/洗车服务共用
    trace::cmdId = std::to_string(trace::nowMs());

    try {
        json body = json::parse(request.payload);
        // channel 决定 reqSource —— 大厅靠它区分"云端命令"与"本地命令"(维修互斥)
        Command::fillDefaults(body, m_settings, request.channel);
        // 协议定位字段: HTTP 来自 URL 路径, MQTT 由 receive 填。
        // 写进 body 是为了让命令对象只认 JSON, 不必知道自己是从哪条通道来的。
        if (!request.productId.empty()) body["productId"] = request.productId;
        if (!request.deviceNum.empty()) body["deviceNum"] = request.deviceNum;

        auto command = Command::createForAction(request.action, body, m_settings);
        if (!command) {
            LOG_WARNING("[CommandService] 不认识的命令, action=" + request.action
                        + ", payload=" + request.payload);
            outcome.code = 400;
            outcome.message = "unsupported command";
            if (replyViaMqtt && hasEndpoint) sendFailure(endpoint, outcome.message, outcome.code);
            return outcome;
        }

        if (!command->parse(body)) {
            LOG_WARNING("[CommandService] 命令报文字段不全, action=" + request.action
                        + ", payload=" + request.payload);
            outcome.code = 400;
            outcome.message = "invalid command payload";
            if (replyViaMqtt && hasEndpoint) sendFailure(endpoint, outcome.message, outcome.code);
            return outcome;
        }

        const Command::Result result = command->execute(lobby);
        outcome = toOutcome(result);
        if (replyViaMqtt) send(command->reply(result));
        return outcome;
    } catch (const json::parse_error& e) {
        LOG_ERROR(std::string("[CommandService] JSON 解析失败, action=") + request.action
                  + ", payload=" + request.payload + ", err=" + e.what());
        outcome.code = 400;
        outcome.message = "invalid json payload";
        // 与改造前一致: 只有命令类端点回失败回执
        if (replyViaMqtt && (endpoint == Command::Endpoint::COMMAND || endpoint == Command::Endpoint::REBOOT)) {
            sendFailure(endpoint, outcome.message, outcome.code);
        }
        return outcome;
    } catch (const std::exception& e) {
        LOG_ERROR(std::string("[CommandService] 命令执行异常, action=") + request.action
                  + ", err=" + e.what());
        outcome.code = 500;
        outcome.message = "command failed";
        if (replyViaMqtt && (endpoint == Command::Endpoint::COMMAND || endpoint == Command::Endpoint::REBOOT)) {
            sendFailure(endpoint, outcome.message, outcome.code);
        }
        return outcome;
    } catch (...) {
        LOG_ERROR("[CommandService] 未知异常, action=" + request.action);
        outcome.code = 500;
        outcome.message = "unknown error";
        return outcome;
    }
}

// MQTT 通道入口: 主题反查端点后交给 dispatch, 协议知识止步于此。
void CommandService::receive(ILobbyService& lobby, const std::string& topic, const std::string& payload) {
    std::string topicKey;
    if (!TopicResolver::resolve(m_settings.topics, m_settings.boxNo, topic, topicKey)) {
        // 旧协议主题(配置更新/设备状态/电磁阀)已不再订阅, 到这里只可能是拼错的主题
        LOG_WARNING("[CommandService] 未识别的主题, topic=" + topic);
        return;
    }

    CommandRequest request;
    request.channel = Channel::Mqtt;
    request.action = topicKey;
    request.payload = payload;
    request.productId = "flexem";
    request.deviceNum = m_settings.boxNo;
    dispatch(request, lobby);
}

// ==================== 发 ====================

bool CommandService::send(const Command::Message& message) {
    return publish(message);
}

bool CommandService::publish(const Command::Message& message) {
    LOG_INFO("[CommandService] 上行 topicKey=" + message.topicKey
             + ", bytes=" + std::to_string(message.payload.size())
             + ", type=" + std::to_string(static_cast<int>(message.type)));

    if (m_sender) {
        m_sender(message);
        return true;
    }
    if (m_mqtt != nullptr) {
        // 只传逻辑 key, MqttService 内部按 config.json 拼真实主题(缓冲/补发共用同一次解析)
        m_mqtt->publishWithBuffer(message.topicKey, message.payload, message.type);
        return true;
    }
    LOG_ERROR("[CommandService] 上行通道未注入, 报文丢弃, topicKey=" + message.topicKey);
    return false;
}

bool CommandService::sendReport(Command::Endpoint endpoint, const std::string& payload,
                                MessageBuffer::MessageType type) {
    return send(Command::Message{Command::keyOf(endpoint), payload, type});
}

void CommandService::sendFailure(Command::Endpoint requestEndpoint, const std::string& message, int code) {
    json body;
    body["message"] = message;
    body["code"] = code;
    body["time"] = static_cast<std::int64_t>(std::time(nullptr));
    send(Command::Message{Command::keyOf(replyEndpointOf(requestEndpoint)), body.dump(),
                          MessageBuffer::MessageType::TYPE_WASHCAR_RESULT});
}

Command::Endpoint CommandService::replyEndpointOf(Command::Endpoint requestEndpoint) {
    return requestEndpoint == Command::Endpoint::READ ? Command::Endpoint::READDATA
                                                     : Command::Endpoint::COMMANDREPLY;
}

// ==================== 命令记录 ====================

void CommandService::recordCommand(Command::Type type, const std::string& deviceId) {
    CommandEntity entity(Command::createId(), Command::toStorage(type), deviceId);
    if (!m_commandDao.insertCommand(entity)) {
        LOG_ERROR("[CommandService] 命令落库失败, cmdId=" + entity.cmdId
                  + ", type=" + std::to_string(static_cast<int>(entity.type))
                  + ", deviceId=" + entity.deviceId);
    }
}

// ==================== 状态 ====================

bool CommandService::isMqttConnected() const {
    return m_mqtt != nullptr && m_mqtt->isConnected();
}

std::vector<std::string> CommandService::subscriptionTopics() const {
    std::vector<std::string> topics;
    for (Command::Endpoint endpoint : {Command::Endpoint::COMMAND, Command::Endpoint::READ,
                                       Command::Endpoint::REBOOT}) {
        topics.push_back(TopicResolver::build(m_settings.topics, m_settings.boxNo,
                                              Command::keyOf(endpoint)));
    }
    return topics;
}
