#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

#include "business_layer/command/mqtt/message_buffer.h"
#include "business_layer/lobby/lobby_object.h"
#include "common/config/config_settings.h"

#include <nlohmann/json.hpp>

class ILobbyService;

// 命令从哪条通道进来。决定 reqSource —— 大厅的维修模式互斥只拒云端命令,
// 所以这个值必须由通道决定, 不能在适配器里手写字符串。
enum class Channel { Mqtt, Http };

inline const char* toString(Channel channel) {
    return channel == Channel::Mqtt ? "mqtt" : "http";
}

// 云端命令: 一条报文 = 一个命令对象。
// 端点、命令种类、回执报文、payload 解析全部收在这一个类里; 子类只表达业务动作。
class Command {
public:
    // ===== 嵌套类型 =====

    // 云端 7 个端点: 下行 3 个有命令对象, 上行 4 个只是报文通道
    enum class Endpoint { COMMAND, READ, REBOOT, COMMANDREPLY, READDATA, MONITOR, PUSHALARM };

    // 命令种类: 只用于落库和日志。跟端点不是一个维度 —— 一条 COMMAND 既可能是启动也可能是停止。
    //
    // 数值是 commands 表 type 列的**持久化契约**: 只能往后追加, 不能插队, 不能调整已有值顺序。
    // 数据层只存 int、不认识这个枚举; 编码/解码统一走
    // Command::toStorage / Command::fromStorage, 不要在别处裸 static_cast。
    enum class Type {
        SOLENOID_OPEN   = 0,    // 打开电磁阀
        SOLENOID_CLOSE  = 1,    // 关闭电磁阀
        CAMERA_HISTORY  = 2,    // 摄像头历史视频
        DEVICE_READ     = 3,    // 读设备状态
        DEVICE_CTRL     = 4,    // 通用设备控制
        FRAME_EXTRACT   = 5,    // 实时提帧
        WASHCAR_START   = 6,    // 启动洗车
        WASHCAR_STOP    = 7,    // 停止洗车
        WASHCAR_RESET   = 8,    // 复位洗车
        CLEAR_ALARM     = 9,    // 清除报警
        CHANGE_MODE     = 10,   // 进/出维修模式
        POINT_ON        = 11,   // 点位打开
        POINT_OFF       = 12,   // 点位关闭
        POINT_RESET     = 13,   // 点位复位
        POINT_STATUS    = 14,   // 点位查询
        OTHER           = 15,   // 其他业务命令
        WASHCAR_READ    = 16,   // 云端 read
        REBOOT          = 17,   // 云端 reboot
        // 驿公里独有: 原先四条都记 OTHER, 台账分不出; 追加值不改变已有语义
        WASHCAR_ABORT        = 18,   // 中止洗车
        WASHCAR_STOP_WORK    = 19,   // 停止营业
        WASHCAR_STOP_SERVICE = 20,   // 停止营业(2)
        WASHCAR_RESET_SAFE   = 21    // 安全复位
    };

    // 一条待发消息: 逻辑主题 key + 报文 + 缓冲类型
    struct Message {
        std::string topicKey;
        std::string payload;
        MessageBuffer::MessageType type = MessageBuffer::MessageType::TYPE_OTHER;
    };

    // 命令执行结果(命令对象不依赖 LobbyResult 的具体形状)
    struct Result {
        bool ok = false;
        int code = 0;
        std::string message;
        std::string boxNo;
        std::unordered_map<std::string, int> points;   // read 回执用
        // 完整业务结果。MQTT 只用上面几个扁平字段组回执, HTTP 适配器要按协议
        // 拼 plcId/faults/step 等, 所以这里保留原对象, 不给每种通道各裁一份。
        std::optional<WashCarOperationResult> washcar;
    };

    // ===== 入口: 端点 + 报文 + 配置切片 → 命令对象; 不认识返回 nullptr =====
    // settings 由 CommandService 持有, 生命期覆盖所有命令对象, 所以对象内部只存指针。
    static std::shared_ptr<Command> create(Endpoint endpoint, const json& body,
                                           const cfg::CommandSettings& settings);

    // ===== 统一入口: 动作名 → 命令对象(两条通道共用) =====
    //   MQTT: action 是端点 key("command"/"read"/"reboot") -> 走 create()
    //   HTTP: action 是路径动作("washcar/start" ...)      -> 走动作表
    // "哪个动作对应哪个大厅方法"这个知识只在这里, 不在适配器里。
    static std::shared_ptr<Command> createForAction(const std::string& action, const json& body,
                                                    const cfg::CommandSettings& settings);

    explicit Command(Type type);
    virtual ~Command() = default;

    // ===== 生命周期: 造出来后按顺序调 =====
    virtual bool parse(const json& body) = 0;            // ① 云端报文 → 业务数据
    virtual Result execute(ILobbyService& lobby) = 0;   // ② 交给大厅执行
    virtual Message reply(const Result& result) const = 0; // ③ 组回执报文

    // ===== 身份 =====
    const std::string& id() const { return m_id; }
    Type type() const { return m_type; }

    // ===== 协议元信息 =====
    virtual Endpoint endpoint() const = 0;
    virtual Endpoint replyEndpoint() const { return Endpoint::COMMANDREPLY; }
    virtual MessageBuffer::MessageType replyMessageType() const {
        return MessageBuffer::MessageType::TYPE_WASHCAR_RESULT;
    }

    // ===== topic 字符串 ↔ Endpoint 映射 (CommandService 路由用) =====
    static bool fromKey(const std::string& key, Endpoint& out);
    static const char* keyOf(Endpoint endpoint);

    // ===== 持久化编解码(commands.type 列的唯一出入口) =====
    static int  toStorage(Type kind);
    static bool fromStorage(int raw, Type& out);   // false = 库里是未知值

    // ===== 内部工具 (实现细节, 外部不需要直接调) =====
    static std::string createId();
    // 补 boxNo/plcId/reqSource。plcId 的唯一口径见 ConfigManager::resolvePlcId()
    // channel 决定 reqSource: "http" -> "http", 其余 -> "mqtt"。
    // reqSource 是维修模式互斥的判断依据(大厅只拒云端命令), 所以必须由通道决定。
    static void fillDefaults(json& body, const cfg::CommandSettings& settings,
                             Channel channel = Channel::Mqtt);

protected:
    static std::int64_t nowSeconds();
    Message buildReply(const Result& result) const;
    // 按值持有(= 每条命令拷一份点位表,几 KB)。故意不用指针:命令对象由工厂造、到处传,
    // 指针一旦指向临时量就悬空,而这个问题只有运行期才炸。按值换掉这个隐患很划算。
    cfg::CommandSettings m_settings;

private:
    std::string m_id;
    Type m_type;
};

// 洗车命令: 云端 payload -> WashCarOperation -> 大厅业务方法。
// 跟状态机里的 WashCarCommand 枚举(命令意图)不是一回事, 所以叫 CloudCommand。
// 启动/停止/复位/机型扩展现在没有行为差异, 由 create() 用 (type, name, invoker) 组装。
class WashCarCloudCommand : public Command {
public:
    using Invoker = LobbyResult<WashCarOperationResult> (ILobbyService::*)(const WashCarOperation&);

    WashCarCloudCommand(Type type, const char* name, Invoker invoker);

    Endpoint endpoint() const override { return Endpoint::COMMAND; }
    bool parse(const json& body) override;
    Result execute(ILobbyService& lobby) override;
    Message reply(const Result& result) const override;

    const WashCarOperation& operation() const { return m_operation; }

protected:
    const char* m_name;
    Invoker m_invoker;
    WashCarOperation m_operation;
};

// 云端 read: 读点位, 回执走 readdata
class WashCarReadCommand : public Command {
public:
    WashCarReadCommand();
    Endpoint endpoint() const override { return Endpoint::READ; }
    Endpoint replyEndpoint() const override { return Endpoint::READDATA; }

    bool parse(const json& body) override;
    Result execute(ILobbyService& lobby) override;
    Message reply(const Result& result) const override;

private:
    WashCarOperation m_operation;
};

// 云端 reboot: 先回执, 再延迟执行重启
class RebootCommand : public Command {
public:
    RebootCommand();
    Endpoint endpoint() const override { return Endpoint::REBOOT; }

    bool parse(const json& body) override;
    Result execute(ILobbyService& lobby) override;
    Message reply(const Result& result) const override;

private:
    bool m_valid = false;
    std::string m_boxNo;
};
