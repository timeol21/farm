#ifndef CHECK_PROTOCOL_NETWORK_GATEWAY_SERVICE_H
#define CHECK_PROTOCOL_NETWORK_GATEWAY_SERVICE_H

#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "common/types.h"

namespace check
{

/*
    数据层 · 南向设备接入通道
    职责：统一管理所有网口设备连接（RTSP / 海康 SDK / Modbus TCP / 网关），
          只负责连接、线程、原始收发、协议会话，不理解业务含义。
    线程模型：一个主线程统一管理子线程（巡检、断线重连、资源回收），
              每台设备一个独立工作子线程，故障隔离。
    分层说明：取帧、设备控制、状态判断全部在数据层设备管理中实现，
              本层只提供原始数据与通信能力。
    当前阶段：桩实现（不真正建连）。
*/
class NetworkGatewayService
{
public:
    // 协议会话
    struct Session
    {
        std::string sessionId;
        DeviceId    deviceId;
        std::string endpoint;
        std::string protocol;       // RTSP / MODBUS_TCP / HIK_SDK / PRIVATE
        int         fd = -1;
        bool        online = false;
    };

    NetworkGatewayService() = default;
    ~NetworkGatewayService();

    bool start();
    void stop();
    bool running() const { return running_; }

    // 设备层申请创建会话（数据层内部，属允许方向，属允许方向）
    std::string createSession(const DeviceId& deviceId,
                              const std::string& endpoint,
                              const std::string& protocol);

    bool closeSession(const std::string& sessionId);
    bool send(const std::string& sessionId, const std::vector<uint8_t>& data);

    bool          sessionOnline(const std::string& sessionId) const;
    size_t        sessionCount() const;

private:
    void superviseLoop();

    mutable std::mutex             mutex_;
    std::map<std::string, Session> sessions_;
    std::thread                    supervisor_;
    bool                           running_ = false;
};

} // namespace check

#endif // CHECK_PROTOCOL_NETWORK_GATEWAY_SERVICE_H
