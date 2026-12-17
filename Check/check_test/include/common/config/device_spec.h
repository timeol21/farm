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
    int  forwardMs   = 3000;    // 正转送料时长（连续转动的兜底时长）
    int  reverseMs   = 3000;    // 反转退料时长（连续反转的兜底时长）
    int  settleMs    = 500;     // 到位后停稳等待，避开机械抖动
    int  repeatGapMs = 2000;    // 两次检测之间的最小间隔
    bool autoReturn  = true;    // 单次检测模式（--inspect）下是否自动反转退出

    /*
        以下四项是"自动流程"（探头触发式）的等待上限，与上面的工艺时长不是一回事：
          forwardTimeoutMs  正转把工件送到检测位的最长等待，超时说明卡料/探头坏
          reverseTimeoutMs  反转把工件退回入口的最长等待
          ejectTimeoutMs    合格件离开检测位（P2 释放）的最长等待
          removalConfirmMs  入口探头无件持续多久才认定"工作人员已拿走"
        超时统一进 Fault，停电机并告警，超时后自动复位回 Idle。
    */
    int  forwardTimeoutMs = 8000;
    int  reverseTimeoutMs = 8000;
    int  ejectTimeoutMs   = 8000;
    int  removalConfirmMs = 800;
    int  reverseMinMs     = 300;    // 反转最短持续时间（P1 已占用时的判定下限）
    int  faultRecoverMs   = 5000;   // Fault 自复位等待
};

/*
    PLC（Modbus RTU over RS485）

    报文格式取自现场验证过的 read_water_level.cpp：
        读 X 区：  01 01 04 00 00 01 FC FA   →  站号1 / 功能码0x01 / 起始0x0400 / 数量1
        应答：     [站号][功能码][字节数][数据...][CRC低][CRC高]
    X0 是数据字节的 bit0，X1 是 bit1，依此类推。
    读 8 个点得到 1 个字节，正好覆盖 X0~X7，一次报文取全部入口信号。

    注意：本类只描述"怎么读"，读到的点位由 ProbeDevice 解释成"有件/无件"。
*/
struct PlcSpec
{
    std::string port       = "/dev/ttyS4";  // RS485 转接的串口
    int         baudrate   = 9600;
    int         databits   = 8;
    std::string parity     = "none";
    int         stopbits   = 1;
    int         slaveId    = 1;             // 站号
    int         function   = 1;             // 1 = 读线圈（X 区按线圈读）
    int         coilBase   = 1024;          // 起始地址 0x0400
    int         coilCount  = 8;             // 读取点数（X0~X7）
    int         timeoutMs  = 200;           // 单次应答超时
    bool        debug      = false;         // 打印收发原始报文（十六进制）
};

/*
    探头 / 光电开关
    信号来源是 PLC 的输入点（X 区），所以探头本身不占串口，
    只声明"挂在哪个 PLC 的哪个点上"，由 ProbeDevice 周期读取。

    debounceMs：连续稳定这么久才承认状态变化，防止机械抖动造成多次触发。
    activeHigh：现场若接常闭/低有效，置 false 即可，不用改代码。
*/
struct ProbeSpec
{
    std::string plcId     = "plc_main";
    std::string point     = "X1";           // X0 / X1 / X2 ...
    int         debounceMs = 40;
    bool        activeHigh = true;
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
    PlcSpec      plc;
    ProbeSpec    probe;
};

} // namespace check

#endif // CHECK_COMMON_CONFIG_DEVICE_SPEC_H
