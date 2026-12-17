// ============================================================
// modbus_output.cpp —— libmodbus RTU 输出实现(见头文件启用说明)
// 仅在 CONFIG+=with_modbus 时参与编译(需要 libmodbus-dev)。
// ============================================================
#include "modbus_output.h"

#ifdef WITH_MODBUS

#include <modbus.h>
#include <cstdint>

ModbusOutput::ModbusOutput(const QString &serialPort, int baud, int slaveId,
                           int coilAddr, QObject *parent)
    : QObject(parent), m_port(serialPort), m_baud(baud),
      m_slave(slaveId), m_coil(coilAddr)
{
}

ModbusOutput::~ModbusOutput()
{
    if (m_ctx) {
        modbus_close(m_ctx);
        modbus_free(m_ctx);
    }
}

bool ModbusOutput::ensureConnected()
{
    if (m_connected)
        return true;
    if (m_ctx) {                       // 重建上下文(上一次连接可能已失效)
        modbus_close(m_ctx);
        modbus_free(m_ctx);
        m_ctx = nullptr;
    }
    m_ctx = modbus_new_rtu(m_port.toLocal8Bit().constData(), m_baud, 'N', 8, 1);
    if (!m_ctx)
        return false;
    modbus_set_slave(m_ctx, m_slave);
    modbus_set_response_timeout(m_ctx, 0, 200000);   // 200ms, 检测节拍内必须返回
    if (modbus_connect(m_ctx) == -1) {
        modbus_free(m_ctx);
        m_ctx = nullptr;
        return false;
    }
    m_connected = true;
    return true;
}

bool ModbusOutput::writeCoil(bool on)
{
    if (!ensureConnected())
        return false;
    const uint8_t value = on ? 1 : 0;
    if (modbus_write_bit(m_ctx, m_coil, value) == -1) {
        m_connected = false;           // 通讯失败, 下次自动重连
        return false;
    }
    return true;
}

#endif // WITH_MODBUS
