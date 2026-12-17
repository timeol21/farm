#ifndef CHECK_DATA_DEVICE_MODBUS_RTU_H
#define CHECK_DATA_DEVICE_MODBUS_RTU_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace check
{
namespace modbus
{

/*
    数据层 · Modbus RTU 报文工具（纯函数，不做 IO）

    现场验证过的报文（read_water_level.cpp）：
        读 X0：01 01 04 00 00 01 FC FA
              站号  功能码  起始地址  数量  CRC低 CRC高
        CRC 多项式 0xA001（反向），初值 0xFFFF，低字节先发。

    为什么单独抽出来：
      1) CRC 与组帧是纯计算，和串口无关，可以脱离硬件单测；
      2) 现场换站号/换起始地址时只改配置，不动通信代码；
      3) 出错时能把收发报文按十六进制打出来，便于对着 PLC 抓包核对。
*/

// Modbus RTU CRC16（多项式 0xA001，初值 0xFFFF）
uint16_t crc16(const uint8_t* data, std::size_t len);

// 组帧：读线圈/输入点（功能码 0x01）。out = 站号 01 起始(2B,大端) 数量(2B,大端) CRC(2B)
bool buildReadCoils(uint8_t  slave,
                    uint16_t address,
                    uint16_t count,
                    std::vector<uint8_t>& out);

// 组帧：写单个线圈（功能码 0x05）。备用，当前流程未使用。
bool buildWriteSingleCoil(uint8_t  slave,
                          uint16_t address,
                          bool     on,
                          std::vector<uint8_t>& out);

/*
    解析读线圈应答：
        [站号][0x01][字节数][数据...][CRC低][CRC高]
    校验站号、功能码、字节数、CRC 全部通过才返回 true。
    bits 按位展开：bits[0] = 第一个点（X0），依此类推。
*/
bool parseReadCoils(const uint8_t* buf,
                    std::size_t    len,
                    uint8_t        slave,
                    std::size_t    expectPoints,
                    std::vector<bool>& bits);

// 十六进制串（日志用）
std::string toHex(const uint8_t* data, std::size_t len);
std::string toHex(const std::vector<uint8_t>& data);

} // namespace modbus
} // namespace check

#endif // CHECK_DATA_DEVICE_MODBUS_RTU_H
