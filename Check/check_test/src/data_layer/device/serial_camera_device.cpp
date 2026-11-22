#include "data_layer/device/serial_camera_device.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <termios.h>
#include <unistd.h>

#include "common/log/logger.h"
#include "common/paths/paths.h"

namespace check
{

namespace
{
// ---- 协议常量（与 check_video/camera_cmd.c 一致）----
const uint8_t kCmdPhoto[5]     = {0x56, 0x00, 0x36, 0x01, 0x00};
const uint8_t kCmdReadLength[5] = {0x56, 0x00, 0x34, 0x01, 0x00};
const uint8_t kCmdReadHead[6]  = {0x56, 0x00, 0x32, 0x0C, 0x00, 0x0A};

// 单张 JPEG 的合理上限，防协议异常时申请巨量内存
const uint32_t kMaxJpegBytes = 16u * 1024u * 1024u;

speed_t baudToSpeed(int baud)
{
    switch (baud)
    {
        case 9600:    return B9600;
        case 19200:   return B19200;
        case 38400:   return B38400;
        case 57600:   return B57600;
        case 115200:  return B115200;
        case 230400:  return B230400;
        case 460800:  return B460800;
        case 921600:  return B921600;
        case 1000000: return B1000000;
        case 1500000: return B1500000;
        case 2000000: return B2000000;
        default:      return B921600;
    }
}

// YYYYMMDD_HHMMSS_mmm，同一毫秒内多相机也不会撞名（文件名里还带相机 id）
std::string fileStamp()
{
    struct timeval tv;
    ::gettimeofday(&tv, nullptr);
    struct tm tmValue;
    ::localtime_r(&tv.tv_sec, &tmValue);

    char buf[40] = {0};
    ::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &tmValue);

    char out[48] = {0};
    ::snprintf(out, sizeof(out), "%s_%03d", buf, (int)(tv.tv_usec / 1000));
    return std::string(out);
}

// 大端 4 字节
uint32_t be32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}
} // namespace

SerialCameraDevice::SerialCameraDevice(const DeviceSpec& config,
                                       NetworkGatewayService& gateway,
                                       FrameBuffer& frameBuffer,
                                       DeviceDataBuffer& dataBuffer)
    : DeviceBase(config, gateway, frameBuffer, dataBuffer)
{
}

SerialCameraDevice::~SerialCameraDevice()
{
    closePort();
}

// ---------------------------------------------------------------- 生命周期

bool SerialCameraDevice::start()
{
    std::lock_guard<std::mutex> lock(ioMutex_);

    if (fd_ >= 0)
    {
        publishState(DeviceState::ONLINE);
        return true;
    }

    if (!openPort())
    {
        publishState(DeviceState::ERROR);
        LOG_ERROR("相机 %s 打开失败：%s（检查是否插好、是否被其它进程占用）",
                  id().c_str(), config_.serial.device.c_str());
        return false;
    }

    publishState(DeviceState::ONLINE);
    LOG_INFO("相机就绪：%s → %s @%d（等待 CAPTURE 触发拍照）",
             id().c_str(), config_.serial.device.c_str(), config_.serial.baudrate);
    return true;
}

bool SerialCameraDevice::stop()
{
    std::lock_guard<std::mutex> lock(ioMutex_);
    closePort();
    publishState(DeviceState::OFFLINE);
    LOG_INFO("相机已关闭：%s", id().c_str());
    return true;
}

bool SerialCameraDevice::poll()
{
    // 轮询线程只做在线判定，绝不在这里发拍照命令：
    // 串口是独占资源，乱入的指令会把检测流程的应答搅乱。
    return fd_ >= 0;
}

bool SerialCameraDevice::openPort()
{
    fd_ = ::open(config_.serial.device.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd_ < 0)
    {
        LOG_ERROR("open(%s) 失败: %s", config_.serial.device.c_str(), ::strerror(errno));
        fd_ = -1;
        return false;
    }

    struct termios tio;
    ::memset(&tio, 0, sizeof(tio));
    if (::tcgetattr(fd_, &tio) != 0)
    {
        LOG_ERROR("tcgetattr(%s) 失败: %s", config_.serial.device.c_str(), ::strerror(errno));
        closePort();
        return false;
    }

    ::cfmakeraw(&tio);
    tio.c_cflag |= CLOCAL | CREAD;
    tio.c_cflag &= ~CRTSCTS;
    tio.c_cflag &= ~CSTOPB;
    tio.c_cflag &= ~PARENB;
    tio.c_cflag &= ~CSIZE;
    tio.c_cflag |= CS8;
    tio.c_iflag &= ~(IXON | IXOFF | IXANY);
    tio.c_cc[VMIN]  = 0;
    tio.c_cc[VTIME] = 0;

    const speed_t speed = baudToSpeed(config_.serial.baudrate);
    ::cfsetispeed(&tio, speed);
    ::cfsetospeed(&tio, speed);

    if (::tcsetattr(fd_, TCSANOW, &tio) != 0)
    {
        LOG_ERROR("tcsetattr(%s) 失败: %s", config_.serial.device.c_str(), ::strerror(errno));
        closePort();
        return false;
    }

    ::tcflush(fd_, TCIOFLUSH);

    // 实测：CDC 相机刚 open 时固件还没就绪，立刻发命令会丢包。
    // 留 150ms 让设备侧枚举完成，这一条不能省。
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    return true;
}

void SerialCameraDevice::closePort()
{
    if (fd_ >= 0)
    {
        ::close(fd_);
        fd_ = -1;
    }
}

// ---------------------------------------------------------------- 收发

bool SerialCameraDevice::writeAll(const uint8_t* data, size_t len, int timeoutMs)
{
    size_t sent = 0;
    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);

    while (sent < len)
    {
        const ssize_t n = ::write(fd_, data + sent, len - sent);
        if (n > 0)
        {
            sent += (size_t)n;
            continue;
        }
        if (n < 0 && errno != EAGAIN && errno != EINTR)
        {
            LOG_ERROR("相机 %s 写串口失败: %s", id().c_str(), ::strerror(errno));
            return false;
        }

        if (std::chrono::steady_clock::now() > deadline)
        {
            LOG_ERROR("相机 %s 写串口超时（%u/%u 字节）", id().c_str(),
                      (unsigned)sent, (unsigned)len);
            return false;
        }

        fd_set wset;
        FD_ZERO(&wset);
        FD_SET(fd_, &wset);
        struct timeval tv;
        tv.tv_sec  = 0;
        tv.tv_usec = 20 * 1000;
        ::select(fd_ + 1, nullptr, &wset, nullptr, &tv);
    }
    return true;
}

bool SerialCameraDevice::readExact(uint8_t* buf, size_t need, int timeoutMs)
{
    size_t got = 0;
    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);

    while (got < need)
    {
        fd_set rset;
        FD_ZERO(&rset);
        FD_SET(fd_, &rset);
        struct timeval tv;
        tv.tv_sec  = 0;
        tv.tv_usec = 50 * 1000;

        const int sel = ::select(fd_ + 1, &rset, nullptr, nullptr, &tv);
        if (sel > 0 && FD_ISSET(fd_, &rset))
        {
            const ssize_t n = ::read(fd_, buf + got, need - got);
            if (n > 0)
            {
                got += (size_t)n;
                continue;
            }
            if (n < 0 && errno != EAGAIN && errno != EINTR)
            {
                LOG_ERROR("相机 %s 读串口失败: %s", id().c_str(), ::strerror(errno));
                return false;
            }
        }
        else if (sel < 0 && errno != EINTR)
        {
            LOG_ERROR("相机 %s select 失败: %s", id().c_str(), ::strerror(errno));
            return false;
        }

        if (std::chrono::steady_clock::now() > deadline)
        {
            break;
        }
    }

    if (got != need)
    {
        LOG_ERROR("相机 %s 读取超时（%u/%u 字节）", id().c_str(),
                  (unsigned)got, (unsigned)need);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- 拍照

bool SerialCameraDevice::writeCommand(const std::string& command)
{
    if (command != "CAPTURE")
    {
        // 相机没有 ON/OFF 语义，交给基类按协议会话处理
        return DeviceBase::writeCommand(command);
    }

    std::string path;
    const int retry = config_.camera.retry > 0 ? config_.camera.retry : 1;

    for (int attempt = 0; attempt < retry; ++attempt)
    {
        if (captureOnce(path))
        {
            return true;
        }
        LOG_WARN("相机 %s 第 %d 次拍照失败", id().c_str(), attempt + 1);
    }

    publishState(DeviceState::ERROR);
    return false;
}

bool SerialCameraDevice::captureOnce(std::string& outPath)
{
    std::lock_guard<std::mutex> lock(ioMutex_);

    if (fd_ < 0)
    {
        LOG_ERROR("相机 %s 未打开，无法拍照", id().c_str());
        return false;
    }

    ::tcflush(fd_, TCIFLUSH);

    // 1) 拍照
    if (!writeAll(kCmdPhoto, sizeof(kCmdPhoto), 1000))
    {
        return false;
    }

    uint8_t ack[5] = {0};
    if (!readExact(ack, sizeof(ack), 2000) || ack[0] != 0x76 || ack[2] != 0x36)
    {
        LOG_ERROR("相机 %s 拍照无有效应答（收到 %02x %02x %02x）",
                  id().c_str(), ack[0], ack[1], ack[2]);
        return false;
    }

    // 2) 等相机把 2560x1440 编码成 JPEG（实测 600ms 足够，配置可调）
    const int encodeWait = config_.camera.encodingWaitMs > 0
                               ? config_.camera.encodingWaitMs : 600;
    std::this_thread::sleep_for(std::chrono::milliseconds(encodeWait));

    // 3) 读图长度
    if (!writeAll(kCmdReadLength, sizeof(kCmdReadLength), 1000))
    {
        return false;
    }

    uint8_t lenBuf[9] = {0};
    if (!readExact(lenBuf, sizeof(lenBuf), 2000) || lenBuf[0] != 0x76 || lenBuf[2] != 0x34)
    {
        LOG_ERROR("相机 %s 读图长度无有效应答", id().c_str());
        return false;
    }

    const uint32_t length = be32(&lenBuf[5]);
    if (length == 0 || length > kMaxJpegBytes)
    {
        LOG_ERROR("相机 %s 返回的图像长度异常：%u", id().c_str(), (unsigned)length);
        return false;
    }

    // 4) 读图数据（整图一次读，分块会错位）
    uint8_t cmd[16] = {0};
    ::memcpy(cmd, kCmdReadHead, sizeof(kCmdReadHead));
    // addr = 0
    cmd[10] = (uint8_t)((length >> 24) & 0xFF);
    cmd[11] = (uint8_t)((length >> 16) & 0xFF);
    cmd[12] = (uint8_t)((length >> 8) & 0xFF);
    cmd[13] = (uint8_t)(length & 0xFF);
    cmd[14] = 0x00;
    cmd[15] = 0xFF;

    if (!writeAll(cmd, sizeof(cmd), 1000))
    {
        return false;
    }

    uint8_t head[5] = {0};
    const int readTimeout = config_.camera.timeoutMs > 0 ? config_.camera.timeoutMs : 3000;
    if (!readExact(head, sizeof(head), readTimeout) || head[0] != 0x76)
    {
        LOG_ERROR("相机 %s 读图数据无有效应答（首字节 %02x）", id().c_str(), head[0]);
        return false;
    }

    std::vector<uint8_t> jpeg(length);
    if (!readExact(jpeg.data(), jpeg.size(), readTimeout))
    {
        return false;
    }

    if (jpeg.size() < 4 || jpeg[0] != 0xFF || jpeg[1] != 0xD8 ||
        jpeg[jpeg.size() - 2] != 0xFF || jpeg[jpeg.size() - 1] != 0xD9)
    {
        LOG_ERROR("相机 %s 收到的数据不是完整 JPEG（%u 字节）",
                  id().c_str(), (unsigned)jpeg.size());
        return false;
    }

    // 5) 落盘：photo/raw/<相机>/<YYYYMMDD_HH>/<时间戳>_<id>.jpg
    const std::string dir = Paths::ensureHourlyDir(config_.image.savePath,
                                                    config_.image.subdir);
    if (dir.empty())
    {
        LOG_ERROR("相机 %s 无法创建图片目录 %s/%s",
                  id().c_str(), config_.image.savePath.c_str(), config_.image.subdir.c_str());
        return false;
    }

    std::string stem = fileStamp();
    stem += "_";
    stem += id();
    const std::string path = dir + "/" + config_.image.filePrefix + stem + ".jpg";

    FILE* fp = ::fopen(path.c_str(), "wb");
    if (fp == nullptr)
    {
        LOG_ERROR("相机 %s 写文件失败：%s（%s）", id().c_str(), path.c_str(), ::strerror(errno));
        return false;
    }
    const size_t written = ::fwrite(jpeg.data(), 1, jpeg.size(), fp);
    ::fclose(fp);

    if (written != jpeg.size())
    {
        LOG_ERROR("相机 %s 写文件不完整：%u/%u",
                  id().c_str(), (unsigned)written, (unsigned)jpeg.size());
        ::unlink(path.c_str());
        return false;
    }

    int width  = 0;
    int height = 0;
    parseJpegSize(jpeg, width, height);

    Frame frame;
    frame.data       = jpeg;
    frame.width      = width;
    frame.height     = height;
    frame.timestampMs = nowMs();
    frame.sourcePath = path;
    publishFrame(frame);

    {
        std::lock_guard<std::mutex> plock(pathMutex_);
        lastPath_ = path;
    }

    publishState(DeviceState::ONLINE);
    LOG_INFO("相机 %s 拍照完成：%s（%u 字节 %dx%d）",
             id().c_str(), path.c_str(), (unsigned)jpeg.size(), width, height);

    outPath = path;
    return true;
}

std::string SerialCameraDevice::lastImagePath() const
{
    std::lock_guard<std::mutex> lock(pathMutex_);
    return lastPath_;
}

void SerialCameraDevice::parseJpegSize(const std::vector<uint8_t>& jpeg,
                                       int& width,
                                       int& height)
{
    width  = 0;
    height = 0;

    size_t i = 2;
    while (i + 9 < jpeg.size())
    {
        if (jpeg[i] != 0xFF)
        {
            ++i;
            continue;
        }

        const uint8_t marker = jpeg[i + 1];
        if (marker == 0xD8 || marker == 0xD9 || (marker >= 0xD0 && marker <= 0xD7))
        {
            i += 2;
            continue;
        }
        if (marker == 0xDA)
        {
            break;   // 进入压缩数据，后面不再有 SOF
        }

        const int segLen = ((int)jpeg[i + 2] << 8) | jpeg[i + 3];
        const bool isSof = (marker >= 0xC0 && marker <= 0xCF) &&
                           marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
        if (isSof)
        {
            height = ((int)jpeg[i + 5] << 8) | jpeg[i + 6];
            width  = ((int)jpeg[i + 7] << 8) | jpeg[i + 8];
            return;
        }

        i += 2 + (size_t)segLen;
    }
}

} // namespace check
