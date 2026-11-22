#ifndef CHECK_COMMON_CONFIG_DEVICE_SPEC_H
#define CHECK_COMMON_CONFIG_DEVICE_SPEC_H

#include <string>

#include "common/types.h"

namespace check
{

/*
    基础设施 · 设备配置模型（纯数据，不含解析逻辑）
    来源：devices.json，由 DeviceSpecBuilder 解析生成。
    约束：
      1) 本文件只描述"配置长什么样"，不得出现任何 JSON 或文件读取代码；
      2) 数据层 DeviceBase / DeviceFactory 只依赖本模型，不接触 JSON；
      3) 每台设备的参数独立完整，不做公共段继承，便于单台调整。
*/

struct SerialSpec
{
    std::string device;         // /dev/ttyACM0
    int         baudrate    = 921600;
    int         databits    = 8;
    std::string parity      = "none";
    int         stopbits    = 1;
    std::string flowControl = "none";    // none / hardware / software
    bool        debug       = false;
    bool        echo        = false;
    int         txCount     = 1024;      // 单次向设备节点写入的长度
};

struct NetworkSpec
{
    std::string endpoint;       // rtsp://ip:554/... 或 ip:502
    std::string protocol;       // RTSP / MODBUS_TCP / HIK_SDK / PRIVATE
    int         timeoutMs = 3000;
};

/*
    串口拍照器的成像与控制参数（来自 check_main 实测代码）
    resolution 只认 IMAGE_SIZE_2560_1440 / IMAGE_SIZE_1920_1080
*/
struct CaptureSpec
{
    std::string resolution      = "IMAGE_SIZE_2560_1440";
    int         encodingWaitMs  = 600;    // 拍照后等待相机编码 JPG
    int         interCameraGapMs = 1500;  // 多相机串行拍照间隔
    int         retry           = 1;
    int         timeoutMs       = 3000;
    bool        saveOnNgOnly    = false;  // false = 全量保留
};

struct OsdSpec
{
    bool        enable    = true;
    int         line      = 3;            // OSD 第几行（0 基）
    std::string format    = "%Y%m%d %H%M%S";
    int         fontType  = 0;
    int         x         = 0;
    int         y         = 0;
    int         color     = 0;
    int         bkColor   = 0;
};

struct ImageSpec
{
    std::string savePath   = "photo/raw"; // 相对项目根
    std::string subdir;                   // front / back / left / right
    std::string filePrefix;
};

struct GpioSpec
{
    int         pin        = 0;
    bool        activeHigh = true;
    std::string initState  = "off";
};

/*
    传输带参数（来自 devices.json 的 conveyor 段）
    时长单位毫秒。forward_ms 是"工件从入口走到检测位"所需的时间，
    由现场实测填入；速度变化后必须重新标定，否则工件会停偏。

    注意：这里只描述"要转多久"，不描述"怎么转"——
    驱动方式（GPIO 继电器 / PLC 变频器 / 串口指令）属于数据层实现细节。
*/
struct ConveyorSpec
{
    int  forwardMs   = 3000;    // 正转送料时长
    int  reverseMs   = 3000;    // 反转退料时长
    int  settleMs    = 500;     // 到位后停稳等待，避开机械抖动
    int  repeatGapMs = 2000;    // 两次检测之间的最小间隔
    bool autoReturn  = true;    // 检测完成后是否自动反转退出（NG 必退）
};

struct DeviceSpec
{
    DeviceId   id;
    std::string name;
    DeviceType type = DeviceType::UNKNOWN;
    std::string typeName;
    bool        enabled   = true;
    std::string parentId;       // 子设备归属的父设备 id（子设备不单独入全局表）
    int         pollIntervalMs = 1000;

    // 相机专属：对应的补光灯设备 id（每台相机一盏独立灯）
    std::string lightId;
    // 相机专属：检测时的拍照顺序（从小到大；0 表示未指定，排最后）
    int         inspectOrder = 0;

    SerialSpec   serial;
    NetworkSpec  network;
    CaptureSpec  camera;
    OsdSpec      osd;
    ImageSpec    image;
    GpioSpec     gpio;
    ConveyorSpec conveyor;
};

} // namespace check

#endif // CHECK_COMMON_CONFIG_DEVICE_SPEC_H
