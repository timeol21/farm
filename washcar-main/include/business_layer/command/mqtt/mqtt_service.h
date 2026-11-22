#pragma once
class MQTTController;
class IMqttProtocol;
class MessageBuffer;
#include "business_layer/command/mqtt/mqtt_object.h"

#include "business_layer/command/mqtt/network_service.h"
#include "business_layer/command/mqtt/protocol.h"
#include "business_layer/command/mqtt/message_buffer.h"
#include "common/config/config_manager.h"
#include <thread>
#include <atomic>
#include <chrono>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <mutex>
#include <functional>
#include <string>
#include <vector>
#include "common/config/config_settings.h"
class MQTTController;
//优化的角度 1.加上消息队列，这样消息发送下来，不能出现堵塞的情况
         // 2.加上重连机制这样当连接断开时，能够自动尝试重新连接MQTT Broker
        //  3.加上心跳机制（简易的），定期发送心跳包以保持连接活跃，并检测连接状态

class IMqttProtocol;

// =============================================================================
// MQTT 消息接收端(端口)
//
// 传输层只认这个接口, 不关心"谁在处理、怎么路由"。
// 定义在这里而不是单开一个头: 它就是 MqttService 的唯一出站端口, 一并阅读更直观。
// 实现方在接入层(现为 presentation_layer/mqtt_controller), 依赖方向仍是 接入层 -> 业务层。
// =============================================================================
class IMqttHandler {
public:
    virtual ~IMqttHandler() = default;

    // 收到一条消息(主题 + payload)。实现方负责解析、造命令、执行业务。
    virtual void handleMqtt(const std::string& topic, const std::string& payload) = 0;

    // 需要订阅的主题。默认空 = 不额外订阅。
    virtual std::vector<std::string> subscriptionTopics() const { return {}; }
};

class MqttService : public INetworkService{
public:
    // 连接参数、账号密码、心跳/重连、7 个主题一次性从配置切片注入。
    // 改动前这里是 5 个散参数 + 3 次运行期读 ConfigManager。
    MqttService(const cfg::MqttSettings& settings,
        IMqttHandler& controller,IMqttProtocol& protocol)
        :  boxNo(settings.boxNo),
           Ip(settings.brokerIp),
           port(settings.port),
           socketFd(-1),
           dispatcher(controller),
           m_protocol(protocol),
           messageBuffer_(MessageBuffer::getInstance()),
           connected_(false)
    {
        boxId = settings.boxNo; // MQTT clientId 先按已验证可稳定连接的盒子号走
        m_topics = settings.topics;
        m_heartbeatSec = settings.heartbeatSec;
        m_reconnectBaseSec = settings.reconnectBaseSec;
        m_reconnectMaxRetry = settings.reconnectMaxRetry;
        m_protocol.setCredentials(settings.username, settings.password);
        running = false;
    }
    ~MqttService();
    
    // 没配 brokerIp = 不接云端。start() 直接返回, 线程立刻结束。
    bool configured() const { return !Ip.empty(); }
    // 装配期一行: "  - MQTT: ip:port" 或 "  - MQTT: 未配置 (跳过)"
    std::string describe() const;
    // 就绪后一行: 只在配置了 broker 时输出
    void printReadyLine() const;

    bool start() override;

    void stop() override;

    // 后台建连: 装配期用它, 不把 broker 连接耗时压在启动序列里。
    // 连不上只记日志, 交给内部 run 循环的退避重连接手。
    void startAsync();

    // 先等建连线程退出, 再断连。顺序反了的话 start() 可能在本函数返回之后
    // 才创建收发线程, 那个线程就没人 join 了。
    void stopAndWait();

    void publish(const std::string& topic, const std::string& payload) override;
      
    void subscribe(const std::string& topic) override;

    // 发布消息（带类型，用于消息缓冲系统）
    void publishWithBuffer(const std::string& topicSuffix, const std::string& payload, MessageBuffer::MessageType msgType);

    // 处理连接断开事件
    void handleConnectionLost();

    // 处理连接恢复事件
    void handleReconnected();

    // 检查是否已连接
    bool isConnected() const override;

    // ===== 仅供单元测试使用的注入点（生产代码不调用这三个）=====
    // 发送替身：非空时 sendMessage 直接走它，完全不碰 socket。
    // 用来模拟"发送成功 / 发送失败 / 可控的第 N 次失败"，测 outbox 的入库与补发路径。
    void setSendOverrideForTest(std::function<bool(const std::string&, const std::string&)> fn)
    { sendOverride_ = std::move(fn); }

    // 模拟连接断开 / 恢复，走的是真实代码读的同一个 connected_ 标志。
    void setConnectedForTest(bool connected) { connected_ = connected; }

    // 手动触发一次补发（真实路径由 run() 主循环调用）。
    void flushBufferedForTest(int maxSend) { sendBufferedMessages(maxSend); }
    
private:
    int processMqttLoop(long waitSec);

    bool reconnectWithRetry();

    void run();

    bool connectBroker();

    bool mqttHandshake();

    bool subscribeWashCarTopics();// 订阅洗车机主题

    MqttPacket receiveMessage(int socketFd,std::string& topic,std::string& payload);

    void closeConnection();

    void handlePacket(const MqttPacket& packet);

    bool sendPacket(const std::vector<uint8_t>& data);

    std::vector<uint8_t> recvPacket();
    // std::string buildPublishPacket(const std::string& topic,const std::string& payload);

    // void onMessage(const std::string& topic,const std::string& payload);
    
    // void subscribe(const std::string& topic);  //订阅主题
    
    // static void loadingSubscribe(int socketFd);

private:
    std::string boxId;

    std::string boxNo;

    std::string userId = "1";//
    
    std::string key;//加密需要使用key去加密，网页生成的key。

    std::string userName;

    std::string password;

    std::string Ip;

    short port;

    int socketFd;

    fd_set readfds_{};

    timeval tv_{};

    // 心跳间隔(秒),从配置切片注入
    int m_heartbeatSec = 30;

    // 7 个业务主题,从配置切片注入(改动前每次都现读 ConfigManager)
    cfg::MqttTopicsConfig m_topics;

    std::thread mqttThread;

    // startAsync() 的建连线程; 与 mqttThread 分开, 因为建连和收发是两个阶段
    std::thread m_launcher;

    std::atomic<bool> running{false};

    IMqttHandler& dispatcher;

    IMqttProtocol& m_protocol;

    std::mutex sendMutex;

    // ================= 消息缓冲相关 =================
    
    // 连接状态（true=已连接，false=未连接）
    std::atomic<bool> connected_{false};

    // 消息缓冲引用
    MessageBuffer& messageBuffer_;

    // 测试注入点；生产路径恒为空，走真实 socket。
    std::function<bool(const std::string&, const std::string&)> sendOverride_;

    // 发送缓冲区中的消息
    void sendBufferedMessages(int maxSend = 2);

    // 拼装 flexem/boxNo/topicSuffix（业务层看不到完整 topic）
    std::string buildTopic(const std::string& topicSuffix) const;

    // 发送消息（内部方法，topicSuffix 内部补上 flexem/boxNo 后再发）
    bool sendMessage(const std::string& topicSuffix, const std::string& payload);

    // ================= 指数退避重连配置 =================

    // 重试基准间隔(秒),从 ConfigManager::mqtt().reconnectBaseSec 读
    int m_reconnectBaseSec = 2;

    // 最大重试次数,从 ConfigManager::mqtt().reconnectMaxRetry 读
    int m_reconnectMaxRetry = 5;

    // 计算指数退避延迟
    int calculateExponentialBackoff(int attempt);

};
