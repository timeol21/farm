// ============================================================
// modbus_output.h —— libmodbus RTU 剔除信号输出(真实实现, 非伪代码)
// 默认【不参与编译】; 启用方式(先安装 libmodbus-dev):
//   qmake CONFIG+=with_modbus && make
// 用法(MainWindow 内, 站号/线圈地址按现场 PLC 接线填写):
//   ModbusOutput *plc = new ModbusOutput("/dev/ttyS3", 9600, 1, 0x10, this);
//   if (!part.ok) plc->writeCoil(true);    // NG 剔除信号
//   else          plc->writeCoil(false);   // OK 复位
// ============================================================
#ifndef MODBUSOUTPUT_H
#define MODBUSOUTPUT_H

#ifdef WITH_MODBUS

#include <QObject>
#include <QString>

class ModbusOutput : public QObject
{
    Q_OBJECT

public:
    explicit ModbusOutput(const QString &serialPort, int baud, int slaveId,
                          int coilAddr, QObject *parent = nullptr);
    ~ModbusOutput() override;

    // 写线圈; 连接断开时自动重连一次再试
    bool writeCoil(bool on);

private:
    bool ensureConnected();

    QString m_port;
    int m_baud;
    int m_slave;
    int m_coil;
    void *m_ctx = nullptr;      // modbus_t* (libmodbus 头文件只在 cpp 中包含)
    bool m_connected = false;
};

#endif // WITH_MODBUS
#endif // MODBUSOUTPUT_H
