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

/*
    YYYYMMDD_HHMMSS_mmm，同一毫秒内多相机也不会撞名（文件名里还带相机 id）

    sec / ms 由调用方（captureOnce）传入，与照片上 OSD 时间同源。
    早先这里是自己取 gettimeofday，结果文件名用的是"落盘时刻"、
    OSD 用的是"拍照前时刻"，跨秒时两者会差 1 秒，溯源对不上。
*/
std::string fileStamp(std::time_t sec, int ms)
{
    struct tm tmValue;
    ::localtime_r(&sec, &tmValue);

    char buf[40] = {0};
    ::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &tmValue);

    char out[48] = {0};
    ::snprintf(out, sizeof(out), "%s_%03d", buf, ms);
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

    /*
        再握手确认固件真的能应答（原厂 GetVersionFun 也是先做这一步）。
        只 sleep 不够：相机重新插拔后固件就绪时间不固定，
        第一次发 OSD 若撞上未就绪，会连应答都收不到。
        握手失败不阻断启动——拍照本身还有 camera.retry 兜底。
    */
    if (!handshake())
    {
        LOG_WARN("相机 %s 版本握手失败，继续启动（拍照有独立重试）", id().c_str());
    }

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

bool SerialCameraDevice::readExact(uint8_t* buf, size_t need, int timeoutMs, bool quiet)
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
        if (!quiet)
        {
            LOG_ERROR("相机 %s 读取超时（%u/%u 字节）", id().c_str(),
                      (unsigned)got, (unsigned)need);
        }
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- 握手

bool SerialCameraDevice::handshake()
{
    /*
        相机是 Linux gadget 设备（Product: Gadget Serial v2.4 / dwc2-gadget），
        USB 枚举成功 ≠ 相机内部处理命令的应用就绪。
        实测：插上后第一次访问可能所有命令都无应答，过一会儿再跑就正常。

        所以这里不假设"打开就能用"，而是最多等 kHandshakeWaitMs：
        每 200ms 发一次版本查询，收到应答为止。等待期间不做别的事。
        正常相机通常第一次就成功（几毫秒），只有刚插上时才需要等。
    */
    const uint8_t cmd[4] = {0x56, 0x00, 0x11, 0x00};

    /*
        实测数据（2026-11-25，PTC5M0 1.05 USB）：
            10:57:39 USB 枚举完成 → 10:57:49 首次收到版本应答，约 10 秒。
        也就是 USB 枚举成功发生在相机内部 Linux 启动早期，
        而处理串口命令的应用要晚近 10 秒才起来，这段窗口里命令全部石沉大海。
        上限取 15 秒，给固件冷启动留余量；正常待机状态下第 1 次就通（约 50ms）。
    */
    const int64_t kHandshakeWaitMs = 15000;
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();

    int attempt = 0;
    while (true)
    {
        ++attempt;

        if (writeAll(cmd, sizeof(cmd), 500))
        {
            uint8_t head[4] = {0};
            if (readExact(head, sizeof(head), 500, true) && head[0] == 0x76 && head[2] == 0x11)
            {
                // 应答后面还跟着长度和版本字符串，一并清掉，避免污染后续命令
                drainInput(50);

                const long long costMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                             std::chrono::steady_clock::now() - begin).count();
                LOG_INFO("相机 %s 握手成功：第 %d 次，用时 %lldms", id().c_str(), attempt, costMs);
                return true;
            }
        }

        drainInput(50);

        const long long waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now() - begin).count();
        if (waitedMs >= kHandshakeWaitMs)
        {
            LOG_ERROR("相机 %s 握手失败：%lldms 内尝试 %d 次均无应答（相机固件未就绪？）",
                      id().c_str(), waitedMs, attempt);
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

// ---------------------------------------------------------------- OSD 时间水印

/*
    原厂协议 0x86「设置 OSD 字符」（camera_cmd.c: SetOSDText）

        56 00 86 <len> | bEnable | line | fontType | x(2) y(2) color(2) bk(2) | textLen | text
        len      = 文本长度 + 12
        整帧长度 = 文本长度 + 16

    应答 76 00 86 01 <line>

    两个必须照原厂做的细节：
      1) x / y / color / bkColor 是 16 位主机序，发送前要高低字节交换（原厂宏 SWAP16）；
      2) 相机内部不保存时间，每拍一张都要重新下发，否则水印会停在上次的时间。
*/
void SerialCameraDevice::drainInput(int quietMs)
{
    if (fd_ < 0 || quietMs <= 0)
    {
        return;
    }

    for (;;)
    {
        fd_set rset;
        FD_ZERO(&rset);
        FD_SET(fd_, &rset);

        struct timeval tv;
        tv.tv_sec  = 0;
        tv.tv_usec = quietMs * 1000;

        const int sel = ::select(fd_ + 1, &rset, nullptr, nullptr, &tv);
        if (sel <= 0 || !FD_ISSET(fd_, &rset))
        {
            break;
        }

        uint8_t sink[64];
        if (::read(fd_, sink, sizeof(sink)) <= 0)
        {
            break;
        }
    }
}

bool SerialCameraDevice::applyOsd(std::time_t sec)
{
    const OsdSpec& osd = config_.osd;
    if (!osd.enable)
    {
        return true;
    }

    // ---- 当前时间（由 captureOnce 传入，与文件名同源）----
    char        text[64] = {0};
    const char* pattern  = osd.format.empty() ? "%Y%m%d %H%M%S" : osd.format.c_str();

    std::tm tmv;
    ::memset(&tmv, 0, sizeof(tmv));
    if (::localtime_r(&sec, &tmv) == nullptr)
    {
        return false;
    }
    if (std::strftime(text, sizeof(text), pattern, &tmv) == 0)
    {
        return false;
    }

    // 协议里长度字段只有 1 字节；相机上限 160 个 ASCII
    size_t textLen = std::strlen(text);
    if (textLen > 160)
    {
        textLen       = 160;
        text[textLen] = '\0';
    }
    if (textLen == 0)
    {
        return false;
    }

    // ---- 组帧并逐行下发 ----
    /*
        4 行必须全下发：目标行显示时间，其余 3 行显式关闭（bEnable=0）。
        OSD 是相机内部状态，只改目标行的话，任何历史残留
        （原厂 demo、别的程序、上次运行留下的行）都会一直叠在画面上。
    */
    bool allOk = true;

    for (int line = 0; line < 4; ++line)
    {
        const bool   show = (line == osd.line);
        const size_t len  = show ? textLen : 0;

        uint8_t frame[4 + 12 + 160] = {0};
        frame[0] = 0x56;
        frame[1] = 0x00;
        frame[2] = 0x86;
        frame[3] = (uint8_t)(len + 12);

        uint8_t* p = frame + 4;
        p[0]  = show ? 0x01 : 0x00;             // bEnable
        p[1]  = (uint8_t)(line & 0xFF);          // 第 N 行（0-3）
        p[2]  = (uint8_t)(osd.fontType & 0xFF);  // 0:16px 1:24px 2:32px
        p[3]  = (uint8_t)((osd.x >> 8) & 0xFF);  // x，高字节先（原厂 SWAP16）
        p[4]  = (uint8_t)(osd.x & 0xFF);
        p[5]  = (uint8_t)((osd.y >> 8) & 0xFF);  // y
        p[6]  = (uint8_t)(osd.y & 0xFF);
        p[7]  = (uint8_t)((osd.color >> 8) & 0xFF); // 字色，RGB555
        p[8]  = (uint8_t)(osd.color & 0xFF);
        p[9]  = (uint8_t)((osd.bkColor >> 8) & 0xFF); // 背景色，RGB555
        p[10] = (uint8_t)(osd.bkColor & 0xFF);
        p[11] = (uint8_t)len;
        if (show)
        {
            ::memcpy(p + 12, text, len);
        }

        const size_t total = 16 + len;
        if (!writeAll(frame, total, 1000))
        {
            allOk = false;
            drainInput(30);
            continue;
        }

        // 只读前 3 字节判断成帧；尾部 2 字节（0x01 和行号）用 drainInput 清掉，
        // 否则残留会被紧接着的下一条命令读走，造成整体错位。
        uint8_t ack[5] = {0};
        if (!(readExact(ack, 3, 1000, true) && ack[0] == 0x76 && ack[2] == 0x86))
        {
            allOk = false;
        }
        drainInput(30);
    }

    return allOk;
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

    /*
        0) 本次拍摄的时间基准：OSD 水印和文件名都用它，只取这一次。
           各自取一次系统时间的话，OSD 取在拍照前、文件名取在落盘后，
           跨秒时两者会差 1 秒，照片上的时间和文件名就对不上，没法溯源。
    */
    struct timeval shotTime;
    ::gettimeofday(&shotTime, nullptr);
    const std::time_t shotSec = shotTime.tv_sec;
    const int         shotMs  = (int)(shotTime.tv_usec / 1000);

    /*
        1) 时间水印：必须在拍照前下发，相机不会自己知道时间。
           失败不阻断拍照（水印只是附加信息）；同时本次会话不再重试，
           避免相机不支持 0x86 时每张图都白等一次 1 秒超时。
    */
    if (!osdDisabled_ && !applyOsd(shotSec))
    {
        osdDisabled_ = true;
        LOG_WARN("相机 %s 设置 OSD 时间水印失败，本次运行不再尝试（拍照不受影响）",
                 id().c_str());
    }

    // 2) 拍照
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

    // 3) 等相机把 2560x1440 编码成 JPEG（实测 600ms 足够，配置可调）
    const int encodeWait = config_.camera.encodingWaitMs > 0
                               ? config_.camera.encodingWaitMs : 600;
    std::this_thread::sleep_for(std::chrono::milliseconds(encodeWait));

    // 4) 读图长度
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

    // 5) 读图数据（整图一次读，分块会错位）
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

    // 6) 落盘：photo/raw/<相机>/<YYYYMMDD_HH>/<时间戳>_<id>.jpg
    const std::string dir = Paths::ensureHourlyDir(config_.image.savePath,
                                                    config_.image.subdir);
    if (dir.empty())
    {
        LOG_ERROR("相机 %s 无法创建图片目录 %s/%s",
                  id().c_str(), config_.image.savePath.c_str(), config_.image.subdir.c_str());
        return false;
    }

    std::string stem = fileStamp(shotSec, shotMs);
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
