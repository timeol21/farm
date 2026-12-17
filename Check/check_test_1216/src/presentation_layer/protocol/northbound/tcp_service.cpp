#include "presentation_layer/protocol/northbound/tcp_service.h"

#include "common/log/logger.h"

namespace check
{

TcpService::TcpService(unsigned short listenPort)
    : listenPort_(listenPort), recvQueue_(512), sendQueue_(512)
{
}

bool TcpService::start()
{
    // [STUB] 真实实现：listen + accept 线程 + 收发线程
    LOG_INFO("[STUB] TcpService::start port=%u", (unsigned)listenPort_);
    running_ = true;
    return true;
}

void TcpService::stop()
{
    if (!running_)
    {
        return;
    }
    LOG_INFO("[STUB] TcpService::stop");
    running_ = false;
}

} // namespace check
