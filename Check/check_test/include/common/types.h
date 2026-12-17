#ifndef CHECK_COMMON_TYPES_H
#define CHECK_COMMON_TYPES_H

#include <cstdint>
#include <string>
#include <vector>

namespace check
{

// 设备唯一标识
typedef std::string DeviceId;

// 设备类型（数据层工厂按此创建具体设备对象）
enum class DeviceType
{
    UNKNOWN = 0,
    SERIAL_CAMERA,      // 串口拍照相机（当前硬件）
    NETWORK_CAMERA,     // 网络相机 RTSP/海康 SDK
    PLC,                // PLC / Modbus
    GATEWAY,            // 网关类（含子设备）
    GPIO_LIGHT,         // GPIO 报警灯 / 指示灯
    CONVEYOR,           // 传输带（全系统唯一，正转送料 / 反转退料）
    PROBE               // 探头 / 光电开关（从 PLC 输入点 X* 取信号，不独立占串口）
};

// 设备状态
enum class DeviceState
{
    OFFLINE = 0,
    CONNECTING,
    ONLINE,
    ERROR
};

// 统一错误码
enum class ErrorCode
{
    OK = 0,
    INVALID_PARAM,
    NOT_FOUND,
    TIMEOUT,
    NOT_READY,
    INTERNAL
};

// 一帧原始图像
struct Frame
{
    std::vector<uint8_t> data;
    int      width       = 0;
    int      height      = 0;
    uint64_t timestampMs = 0;

    // 该帧在磁盘上的原图路径（相机落盘后填写）。
    // 业务层据此入库、AI 直接拿它做推理输入，不必把几百 KB 数据再写一遍临时文件。
    std::string sourcePath;
};

// 设备数据快照（写入设备数据缓冲）
struct DeviceData
{
    DeviceState              state = DeviceState::OFFLINE;
    std::string              payload;      // 原始数据（JSON 字符串，具体格式由设备决定）
    std::vector<std::string> alarms;       // 告警信息
    uint64_t                 timestampMs = 0;
};

uint64_t    nowMs();
const char* toString(DeviceState state);
const char* toString(DeviceType type);
const char* toString(ErrorCode code);
DeviceType  deviceTypeFromString(const std::string& name);

} // namespace check

#endif // CHECK_COMMON_TYPES_H
