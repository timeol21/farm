#include "data_layer/device/modbus_rtu.h"

#include <cstdio>

namespace check
{
namespace modbus
{

uint16_t crc16(const uint8_t* data, std::size_t len)
{
    uint16_t crc = 0xFFFF;
    for (std::size_t i = 0; i < len; ++i)
    {
        crc ^= (uint16_t)data[i];
        for (int bit = 0; bit < 8; ++bit)
        {
            if (crc & 0x0001)
            {
                crc = (uint16_t)((crc >> 1) ^ 0xA001);
            }
            else
            {
                crc >>= 1;
            }
        }
    }
    return crc;
}

namespace
{
void appendCrc(std::vector<uint8_t>& frame)
{
    const uint16_t crc = crc16(&frame[0], frame.size());
    frame.push_back((uint8_t)(crc & 0xFF));         // 低字节先发
    frame.push_back((uint8_t)((crc >> 8) & 0xFF));
}
} // namespace

bool buildReadCoils(uint8_t slave, uint16_t address, uint16_t count,
                    std::vector<uint8_t>& out)
{
    if (count == 0 || count > 2000)
    {
        return false;
    }

    out.clear();
    out.reserve(8);
    out.push_back(slave);
    out.push_back(0x01);
    out.push_back((uint8_t)((address >> 8) & 0xFF));
    out.push_back((uint8_t)(address & 0xFF));
    out.push_back((uint8_t)((count >> 8) & 0xFF));
    out.push_back((uint8_t)(count & 0xFF));
    appendCrc(out);
    return true;
}

bool buildWriteSingleCoil(uint8_t slave, uint16_t address, bool on,
                          std::vector<uint8_t>& out)
{
    out.clear();
    out.reserve(8);
    out.push_back(slave);
    out.push_back(0x05);
    out.push_back((uint8_t)((address >> 8) & 0xFF));
    out.push_back((uint8_t)(address & 0xFF));
    out.push_back(on ? 0xFF : 0x00);
    out.push_back(0x00);
    appendCrc(out);
    return true;
}

bool parseReadCoils(const uint8_t* buf, std::size_t len, uint8_t slave,
                    std::size_t expectPoints, std::vector<bool>& bits)
{
    bits.clear();

    // 最短：站号 + 功能码 + 字节数 + 1 数据 + CRC(2) = 6
    if (buf == nullptr || len < 6)
    {
        return false;
    }
    if (buf[0] != slave || buf[1] != 0x01)
    {
        return false;
    }

    const std::size_t byteCount = buf[2];
    if (byteCount == 0 || len < 3 + byteCount + 2)
    {
        return false;
    }

    // CRC 校验：最后两字节是 CRC 低、高
    const std::size_t bodyLen = 3 + byteCount;
    const uint16_t recv = (uint16_t)(buf[bodyLen] | ((uint16_t)buf[bodyLen + 1] << 8));
    if (crc16(buf, bodyLen) != recv)
    {
        return false;
    }

    bits.reserve(byteCount * 8);
    for (std::size_t i = 0; i < byteCount; ++i)
    {
        const uint8_t value = buf[3 + i];
        for (int bit = 0; bit < 8; ++bit)
        {
            bits.push_back(((value >> bit) & 0x01) != 0);
        }
    }

    if (expectPoints > 0 && bits.size() < expectPoints)
    {
        bits.clear();
        return false;
    }
    return true;
}

std::string toHex(const uint8_t* data, std::size_t len)
{
    std::string out;
    out.reserve(len * 3);
    char part[4] = {0};
    for (std::size_t i = 0; i < len; ++i)
    {
        ::snprintf(part, sizeof(part), "%02X ", data[i]);
        out += part;
    }
    if (!out.empty())
    {
        out.erase(out.size() - 1);
    }
    return out;
}

std::string toHex(const std::vector<uint8_t>& data)
{
    return data.empty() ? std::string() : toHex(&data[0], data.size());
}

} // namespace modbus
} // namespace check
