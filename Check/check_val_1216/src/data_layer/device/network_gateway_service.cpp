#include "data_layer/device/network_gateway_service.h"

#include <chrono>

#include "common/log/logger.h"

namespace check
{

NetworkGatewayService::~NetworkGatewayService()
{
    stop();
}

bool NetworkGatewayService::start()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (running_)
    {
        return true;
    }

    running_    = true;
    supervisor_ = std::thread(&NetworkGatewayService::superviseLoop, this);

    LOG_INFO("[STUB] NetworkGatewayService::start（主管理线程已启动）");
    return true;
}

void NetworkGatewayService::stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_)
        {
            return;
        }
        running_ = false;
    }

    if (supervisor_.joinable())
    {
        supervisor_.join();
    }

    std::lock_guard<std::mutex> lock(mutex_);
    sessions_.clear();
    LOG_INFO("[STUB] NetworkGatewayService::stop");
}

std::string NetworkGatewayService::createSession(const DeviceId& deviceId,
                                                 const std::string& endpoint,
                                                 const std::string& protocol)
{
    static unsigned seq = 0;

    Session session;
    {
        std::lock_guard<std::mutex> lock(mutex_);

        char id[64] = {0};
        ::snprintf(id, sizeof(id), "sess_%s_%u", deviceId.c_str(), ++seq);

        session.sessionId = id;
        session.deviceId  = deviceId;
        session.endpoint  = endpoint;
        session.protocol  = protocol;
        session.online    = false;      // [STUB] 真实实现由连接成功回调置 true

        sessions_[session.sessionId] = session;
    }

    LOG_INFO("[STUB] createSession id=%s device=%s endpoint=%s protocol=%s",
             session.sessionId.c_str(), deviceId.c_str(),
             endpoint.c_str(), protocol.c_str());
    return session.sessionId;
}

bool NetworkGatewayService::closeSession(const std::string& sessionId)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return sessions_.erase(sessionId) > 0;
}

bool NetworkGatewayService::send(const std::string& sessionId,
                                 const std::vector<uint8_t>& data)
{
    std::lock_guard<std::mutex> lock(mutex_);

    std::map<std::string, Session>::iterator it = sessions_.find(sessionId);
    if (it == sessions_.end())
    {
        return false;
    }

    // [STUB] 真实实现：write(fd, ...) 或协议会话 send
    LOG_DEBUG("[STUB] send session=%s bytes=%u", sessionId.c_str(),
              (unsigned)data.size());
    return true;
}

bool NetworkGatewayService::sessionOnline(const std::string& sessionId) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::map<std::string, Session>::const_iterator it = sessions_.find(sessionId);
    return it != sessions_.end() && it->second.online;
}

size_t NetworkGatewayService::sessionCount() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return sessions_.size();
}

void NetworkGatewayService::superviseLoop()
{
    // [STUB] 真实实现：周期巡检连接、断线重连（指数退避）、资源回收
    while (true)
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!running_)
            {
                return;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

} // namespace check
