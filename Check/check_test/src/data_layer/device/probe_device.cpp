#include "data_layer/device/probe_device.h"

#include <cstdio>
#include <cstdlib>

#include "common/buffer/buffer.h"
#include "common/log/logger.h"
#include "data_layer/device/device_manager.h"
#include "data_layer/device/plc_device.h"

namespace check
{

namespace
{
// "X1" → 1，"x0" → 0，"2" → 2；非法返回 -1
int parsePointIndex(const std::string& point)
{
    if (point.empty())
    {
        return -1;
    }

    const char* text = point.c_str();
    if (text[0] == 'X' || text[0] == 'x')
    {
        ++text;
    }
    if (*text == '\0')
    {
        return -1;
    }

    char* end = nullptr;
    const long value = ::strtol(text, &end, 10);
    if (end == text || value < 0 || value > 63)
    {
        return -1;
    }
    return (int)value;
}
} // namespace

ProbeDevice::ProbeDevice(const DeviceSpec& config,
                         NetworkGatewayService& gateway,
                         FrameBuffer& frameBuffer,
                         DeviceDataBuffer& dataBuffer)
    : DeviceBase(config, gateway, frameBuffer, dataBuffer)
{
}

ProbeDevice* ProbeDevice::from(DeviceBase* device)
{
    if (device == nullptr || device->type() != DeviceType::PROBE)
    {
        return nullptr;
    }
    return dynamic_cast<ProbeDevice*>(device);
}

bool ProbeDevice::init()
{
    if (!DeviceBase::init())
    {
        return false;
    }

    pointIndex_ = parsePointIndex(config_.probe.point);
    if (pointIndex_ < 0)
    {
        LOG_ERROR("探头[%s] 点位 %s 非法，应为 X0~X63", id().c_str(),
                  config_.probe.point.c_str());
        return false;
    }

    LOG_INFO("探头[%s] 点位=%s(bit%d) 所属PLC=%s 消抖=%d ms %s",
             id().c_str(), config_.probe.point.c_str(), pointIndex_,
             config_.probe.plcId.c_str(), config_.probe.debounceMs,
             config_.probe.activeHigh ? "" : "(低有效)");
    return true;
}

void ProbeDevice::bind(DeviceManager& manager)
{
    DeviceBase* dev = manager.get(config_.probe.plcId);
    plc_ = PlcDevice::from(dev);

    if (plc_ == nullptr)
    {
        LOG_WARN("探头[%s] 找不到所属 PLC[%s]（可能未启用或类型不是 PLC），"
                 "本探头将始终报无件",
                 id().c_str(), config_.probe.plcId.c_str());
    }
}

bool ProbeDevice::start()
{
    if (!DeviceBase::start())
    {
        return false;
    }

    candidate_        = active_;
    candidateSinceMs_ = nowMs();
    return true;
}

bool ProbeDevice::readRaw() const
{
    if (plc_ == nullptr)
    {
        return false;
    }

    bool value = plc_->bit(pointIndex_);
    if (!config_.probe.activeHigh)
    {
        value = !value;
    }
    return value;
}

bool ProbeDevice::sampleRaw(bool& level) const
{
    if (plc_ == nullptr)
    {
        return false;
    }
    level = readRaw();
    return true;
}

bool ProbeDevice::linkOk() const
{
    return plc_ != nullptr && plc_->linked();
}

bool ProbeDevice::poll()
{
    bool raw = false;
    if (!sampleRaw(raw))
    {
        const uint64_t now = nowMs();
        if (!warnedNoPlc_ || now - lastWarnMs_ > 30000)
        {
            warnedNoPlc_ = true;
            lastWarnMs_  = now;
            LOG_WARN("探头[%s] 未绑定 PLC，无法采样", id().c_str());
        }
        publishState(DeviceState::ERROR);
        return true;
    }

    const uint64_t now = nowMs();

    // 消抖：候选状态稳定超过 debounceMs 才承认
    if (raw != candidate_)
    {
        candidate_        = raw;
        candidateSinceMs_ = now;
    }

    const int debounce = config_.probe.debounceMs;
    if (candidate_ != active_ && (now - candidateSinceMs_) >= (uint64_t)debounce)
    {
        const bool rising = candidate_ && !active_;
        active_ = candidate_;

        if (rising)
        {
            ++edges_;
            LOG_INFO("探头[%s] %s 有件（第 %u 次到达）", id().c_str(),
                     config_.probe.point.c_str(), (unsigned)edges_);
        }
        else
        {
            LOG_INFO("探头[%s] %s 无件", id().c_str(), config_.probe.point.c_str());
        }

        DeviceData data;
        data.state       = DeviceState::ONLINE;
        data.timestampMs = now;
        char payload[96] = {0};
        ::snprintf(payload, sizeof(payload),
                   "{\"point\":\"%s\",\"active\":%d,\"edges\":%u}",
                   config_.probe.point.c_str(), active_ ? 1 : 0, (unsigned)edges_);
        data.payload = payload;
        dataBuffer_.update(id(), data);
    }

    publishState(linkOk() ? DeviceState::ONLINE : DeviceState::ERROR);
    return true;
}

} // namespace check
