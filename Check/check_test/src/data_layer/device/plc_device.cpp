#include "data_layer/device/plc_device.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

#include "common/buffer/buffer.h"
#include "common/log/logger.h"
#include "data_layer/device/modbus_rtu.h"

namespace check
{

namespace
{
// 通信恢复重试间隔：串口没插好时不要每秒刷屏
const uint64_t kRetryIntervalMs = 5000;
// 同一类失败日志的最小间隔
const uint64_t kWarnIntervalMs  = 10000;
// 单次应答缓冲上限（8 个点只需 6 字节，留余量）
const int      kRxBufferSize    = 256;
} // namespace

PlcDevice::PlcDevice(const DeviceSpec& config,
                     NetworkGatewayService& gateway,
                     FrameBuffer& frameBuffer,
                     DeviceDataBuffer& dataBuffer)
    : DeviceBase(config, gateway, frameBuffer, dataBuffer)
{
}

PlcDevice::~PlcDevice()
{
    closePort();
}

PlcDevice* PlcDevice::from(DeviceBase* device)
{
    if (device == nullptr || device->type() != DeviceType::PLC)
    {
        return nullptr;
    }
    return dynamic_cast<PlcDevice*>(device);
}

bool PlcDevice::init()
{
    if (!DeviceBase::init())
    {
        return false;
    }

    const PlcSpec& plc = config_.plc;
    LOG_INFO("PLC[%s] 配置：%s %d 8N1 站号=%d 起始=0x%04X 点数=%d 超时=%d ms",
             id().c_str(), plc.port.c_str(), plc.baudrate, plc.slaveId,
             (unsigned)plc.coilBase, plc.coilCount, plc.timeoutMs);
    return true;
}

bool PlcDevice::start()
{
    if (!DeviceBase::start())
    {
        return false;
    }

    if (!openPort())
    {
        // 打不开不是致命错误：可能只是还没接线，或本机（WSL）没有这个串口。
        // 上层会因长时间收不到上升沿而进故障保护，不会误动作。
        markFailure("串口打开失败");
        LOG_WARN("PLC[%s] 串口 %s 打不开（errno=%d %s），探头信号将不可用；"
                 "接线后无需重启，程序会每 %llu ms 自动重试",
                 id().c_str(), config_.plc.port.c_str(), errno, ::strerror(errno),
                 (unsigned long long)kRetryIntervalMs);
        return true;
    }

    LOG_INFO("PLC[%s] 串口就绪：%s @ %d", id().c_str(),
             config_.plc.port.c_str(), config_.plc.baudrate);
    return true;
}

bool PlcDevice::stop()
{
    closePort();
    return DeviceBase::stop();
}

bool PlcDevice::openPort()
{
    closePort();

    const PlcSpec& plc = config_.plc;
    fd_ = ::open(plc.port.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd_ < 0)
    {
        return false;
    }

    struct termios tty;
    ::memset(&tty, 0, sizeof(tty));
    if (::tcgetattr(fd_, &tty) != 0)
    {
        closePort();
        return false;
    }

    speed_t speed = B9600;
    switch (plc.baudrate)
    {
        case 4800:   speed = B4800;   break;
        case 9600:   speed = B9600;   break;
        case 19200:  speed = B19200;  break;
        case 38400:  speed = B38400;  break;
        case 57600:  speed = B57600;  break;
        case 115200: speed = B115200; break;
        default:     speed = B9600;   break;
    }
    ::cfsetospeed(&tty, speed);
    ::cfsetispeed(&tty, speed);

    tty.c_cflag &= ~PARENB;                 // 无校验
    tty.c_cflag &= ~CSTOPB;                 // 1 停止位
    tty.c_cflag &= ~CSIZE;
    tty.c_cflag |= CS8;                     // 8 数据位
    tty.c_cflag &= ~CRTSCTS;                // 关硬件流控
    tty.c_cflag |= CREAD | CLOCAL;

    tty.c_iflag &= ~(IXON | IXOFF | IXANY);
    tty.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL);
    tty.c_oflag = 0;
    tty.c_lflag = 0;

    // 读由 select 控制超时，这里设成"有就返回"
    tty.c_cc[VMIN]  = 0;
    tty.c_cc[VTIME] = 0;

    if (::tcsetattr(fd_, TCSANOW, &tty) != 0)
    {
        closePort();
        return false;
    }

    ::tcflush(fd_, TCIOFLUSH);
    openedOnce_ = true;
    return true;
}

void PlcDevice::closePort()
{
    if (fd_ >= 0)
    {
        ::close(fd_);
        fd_ = -1;
    }
    linked_ = false;
}

bool PlcDevice::readOnce(std::vector<bool>& bits)
{
    if (fd_ < 0)
    {
        return false;
    }

    const PlcSpec& plc = config_.plc;

    std::vector<uint8_t> frame;
    if (!modbus::buildReadCoils((uint8_t)plc.slaveId, (uint16_t)plc.coilBase,
                                (uint16_t)plc.coilCount, frame))
    {
        return false;
    }

    if (plc.debug)
    {
        LOG_DEBUG("PLC[%s] TX: %s", id().c_str(), modbus::toHex(frame).c_str());
    }

    // 发之前清掉残留应答，避免上一帧的尾巴被当成本帧
    ::tcflush(fd_, TCIFLUSH);

    const ssize_t sent = ::write(fd_, &frame[0], frame.size());
    if (sent != (ssize_t)frame.size())
    {
        return false;
    }
    ::tcdrain(fd_);

    // 等应答：Modbus RTU 应答通常 < 20 ms，超时配 200 ms 足够
    const int timeoutMs = plc.timeoutMs > 0 ? plc.timeoutMs : 200;
    fd_set readSet;
    FD_ZERO(&readSet);
    FD_SET(fd_, &readSet);
    struct timeval tv;
    tv.tv_sec  = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;

    const int ready = ::select(fd_ + 1, &readSet, nullptr, nullptr, &tv);
    if (ready <= 0)
    {
        return false;
    }

    uint8_t buf[kRxBufferSize];
    const ssize_t len = ::read(fd_, buf, sizeof(buf));
    if (len <= 0)
    {
        return false;
    }

    if (plc.debug)
    {
        LOG_DEBUG("PLC[%s] RX: %s", id().c_str(),
                  modbus::toHex(buf, (size_t)len).c_str());
    }

    return modbus::parseReadCoils(buf, (size_t)len, (uint8_t)plc.slaveId,
                                  (size_t)plc.coilCount, bits);
}

bool PlcDevice::poll()
{
    // 没打开就按间隔重试；接线插上后自动恢复，不用重启程序
    if (fd_ < 0)
    {
        const uint64_t now = nowMs();
        if (!openedOnce_ || now - lastRetryMs_ >= kRetryIntervalMs)
        {
            lastRetryMs_ = now;
            if (openPort())
            {
                LOG_INFO("PLC[%s] 串口恢复：%s", id().c_str(),
                         config_.plc.port.c_str());
            }
        }
        if (fd_ < 0)
        {
            publishState(DeviceState::ERROR);
            return true;
        }
    }

    std::vector<bool> bits;
    if (!readOnce(bits))
    {
        markFailure("读取超时或 CRC 错");
        publishState(DeviceState::ERROR);
        return true;
    }

    {
        std::lock_guard<std::mutex> lock(bitsMutex_);
        bits_ = bits;
    }

    if (!linked_)
    {
        linked_ = true;
        LOG_INFO("PLC[%s] 通信正常，已读到 %u 个 X 点",
                 id().c_str(), (unsigned)bits.size());
    }

    // 位图转成可读的 X0..Xn 串，供 device/status 接口查看
    std::string summary;
    char part[16] = {0};
    for (size_t i = 0; i < bits.size(); ++i)
    {
        ::snprintf(part, sizeof(part), "X%u=%d ", (unsigned)i, bits[i] ? 1 : 0);
        summary += part;
    }

    DeviceData data;
    data.state       = DeviceState::ONLINE;
    data.payload     = summary;
    data.timestampMs = nowMs();
    dataBuffer_.update(id(), data);

    publishState(DeviceState::ONLINE);
    return true;
}

void PlcDevice::markFailure(const char* reason)
{
    linked_ = false;

    const uint64_t now = nowMs();
    if (now - lastWarnMs_ < kWarnIntervalMs)
    {
        return;
    }
    lastWarnMs_ = now;
    LOG_WARN("PLC[%s] %s（%s），沿用上一次位图", id().c_str(), reason,
             config_.plc.port.c_str());
}

bool PlcDevice::bit(int index) const
{
    if (index < 0)
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(bitsMutex_);
    if ((size_t)index >= bits_.size())
    {
        return false;
    }
    return bits_[(size_t)index];
}

int PlcDevice::bitCount() const
{
    std::lock_guard<std::mutex> lock(bitsMutex_);
    return (int)bits_.size();
}

void PlcDevice::injectBits(const std::vector<bool>& bits)
{
    std::lock_guard<std::mutex> lock(bitsMutex_);
    bits_ = bits;
    linked_ = true;
}

} // namespace check
