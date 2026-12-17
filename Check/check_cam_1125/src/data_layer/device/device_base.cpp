#include "data_layer/device/device_base.h"

#include "common/buffer/buffer.h"
#include "common/log/logger.h"
#include "data_layer/device/network_gateway_service.h"

namespace check
{

DeviceBase::DeviceBase(const DeviceSpec& config,
                       NetworkGatewayService& gateway,
                       FrameBuffer& frameBuffer,
                       DeviceDataBuffer& dataBuffer)
    : config_(config),
      gateway_(gateway),
      frameBuffer_(frameBuffer),
      dataBuffer_(dataBuffer)
{
}

bool DeviceBase::init()
{
    // 建立通信资源：网口设备申请协议会话；串口设备由子类打开设备节点
    if (!config_.network.endpoint.empty())
    {
        sessionId_ = gateway_.createSession(config_.id,
                                            config_.network.endpoint,
                                            config_.network.protocol);
    }

    publishState(DeviceState::CONNECTING);
    return true;
}

bool DeviceBase::start()
{
    // [STUB] 子类按需实现真实启动流程
    publishState(DeviceState::ONLINE);
    LOG_INFO("device[%s] start (type=%s)", config_.id.c_str(),
             toString(config_.type));
    return true;
}

bool DeviceBase::stop()
{
    if (!sessionId_.empty())
    {
        gateway_.closeSession(sessionId_);
        sessionId_.clear();
    }
    publishState(DeviceState::OFFLINE);
    LOG_INFO("device[%s] stop", config_.id.c_str());
    return true;
}

bool DeviceBase::readData(DeviceData& out) const
{
    return dataBuffer_.get(config_.id, out);
}

bool DeviceBase::writeCommand(const std::string& command)
{
    if (sessionId_.empty())
    {
        // 串口类设备不经过网络网关会话，真实实现应直接写设备节点。
        // [STUB] 硬件驱动未接入，此处按框架约定直接返回成功。
        if (!config_.serial.device.empty())
        {
            LOG_INFO("[STUB] device[%s] writeCommand(%s) 本地串口链路未接入，按成功处理",
                     config_.id.c_str(), command.c_str());
            return true;
        }

        LOG_WARN("device[%s] writeCommand 无可用会话", config_.id.c_str());
        return false;
    }

    std::vector<uint8_t> bytes(command.begin(), command.end());
    return gateway_.send(sessionId_, bytes);
}

bool DeviceBase::poll()
{
    // [STUB] 子类实现真实轮询（读寄存器 / 拍照 / 拉流）
    return true;
}

void DeviceBase::publishState(DeviceState state)
{
    state_ = state;

    DeviceData data;
    data.state       = state;
    data.timestampMs = nowMs();

    DeviceData old;
    if (dataBuffer_.get(config_.id, old))
    {
        data.payload = old.payload;
        data.alarms  = old.alarms;
    }

    dataBuffer_.update(config_.id, data);
}

void DeviceBase::publishFrame(const Frame& frame)
{
    frameBuffer_.update(config_.id, frame);
}

} // namespace check
