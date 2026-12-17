#ifndef CHECK_DATA_DEVICE_SERIAL_CAMERA_DEVICE_H
#define CHECK_DATA_DEVICE_SERIAL_CAMERA_DEVICE_H

#include <ctime>
#include <mutex>
#include <string>

#include "data_layer/device/device_base.h"

namespace check
{

/*
    数据层 · 串口拍照相机（USB CDC 虚拟串口，PTC 系列）

    === 为什么单独成类 ===
    这类相机不是 UVC，没有 /dev/video*，而是插上后出现一个
    /dev/ttyACMx，用一套私有二进制指令把 JPEG 整包读出来。
    因此它的"拍照"不是取流，而是"发命令 → 等编码 → 读长度 → 读数据 → 存盘"，
    必须有自己的产品类，不能塞进通用桩。

    === 协议（实测于 PTC5M0 1.05(USB)，与 check_video/camera_cmd.c 一致）===
      命令帧固定以 0x56 开头，应答以 0x76 开头。
      版本查询   56 00 11 00                          → 76 00 11 00 04 <name...>
      拍照       56 00 36 01 00                       → 76 00 36 00 00
      读图长度   56 00 34 01 00                       → 76 00 34 00 04 <len:4B 大端>
      读图数据   56 00 32 0C 00 0A <addr:4B> <n:4B> 00 FF
                                                      → 76 00 32 00 00 <jpeg:n 字节>
      说明：读数据必须"整图一次读"，分块读会在第二块之后错位（实测），
            整图 270KB 仅约 20ms，无需分块。

    === 职责边界 ===
      本类只负责：打开串口、发拍照命令、把 JPEG 落到 photo/raw/<相机>/<小时>/、
                  把这一帧发布到 FrameBuffer。
      定时、判定、AI 识别都不在这里（属于业务层 InspectionService）。

    === 何时会真的拍照 ===
      只有 writeCommand("CAPTURE") 会触发。轮询线程调用的 poll() 不发命令，
      避免和检测流程抢串口。
*/
class SerialCameraDevice : public DeviceBase
{
public:
    SerialCameraDevice(const DeviceSpec& config,
                       NetworkGatewayService& gateway,
                       FrameBuffer& frameBuffer,
                       DeviceDataBuffer& dataBuffer);
    ~SerialCameraDevice() override;

    SerialCameraDevice(const SerialCameraDevice&) = delete;
    SerialCameraDevice& operator=(const SerialCameraDevice&) = delete;

    bool start() override;
    bool stop() override;
    bool poll() override;

    // 只接受 CAPTURE：完成一次"拍照 + 落盘 + 发布帧"
    bool writeCommand(const std::string& command) override;

    // 最近一次落盘的原图绝对路径（空表示还没拍过）
    std::string lastImagePath() const;

private:
    bool openPort();
    void closePort();

    /*
        拍照前下发时间水印（原厂 0x86 OSD 命令）。
        相机不会自己知道当前时间，每条 OSD 文本都要在拍照前由主机重新下发。
        失败只告警、不阻断拍照——水印是附加信息，不能因为它让产线停摆。

        sec 由 captureOnce 统一提供，与文件名时间戳同源：
        两处各取一次系统时间会在跨秒时差 1 秒，图片上的时间和文件名就对不上。
    */
    bool applyOsd(std::time_t sec);

    // 版本查询握手（56 00 11 00）。原厂 GetVersionFun() 同做法，用于确认固件就绪。
    bool handshake();

    // 丢弃串口输入缓冲区里的残留字节：不打日志。
    // 用于清掉 OSD 应答里我们不关心的尾部字节，避免污染下一条命令。
    void drainInput(int quietMs);

    // 一次完整拍照；成功时 outPath 为该图绝对路径
    bool captureOnce(std::string& outPath);

    bool writeAll(const uint8_t* data, size_t len, int timeoutMs);
    // quiet=true 时失败不打 ERROR：OSD 这类"失败可容忍"的命令用
    bool readExact(uint8_t* buf, size_t need, int timeoutMs, bool quiet = false);

    // 从 JPEG 的 SOF 段读出宽高；失败保持 0
    static void parseJpegSize(const std::vector<uint8_t>& jpeg, int& width, int& height);

    int         fd_ = -1;
    std::mutex  ioMutex_;

    bool        osdDisabled_ = false; // OSD 失败一次后本次会话不再尝试，避免每张图等超时

    mutable std::mutex pathMutex_;
    std::string        lastPath_;
};

} // namespace check

#endif // CHECK_DATA_DEVICE_SERIAL_CAMERA_DEVICE_H
