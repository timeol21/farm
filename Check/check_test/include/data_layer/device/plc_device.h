#ifndef CHECK_DATA_DEVICE_PLC_DEVICE_H
#define CHECK_DATA_DEVICE_PLC_DEVICE_H

#include <mutex>
#include <string>
#include <vector>

#include "data_layer/device/device_base.h"

namespace check
{

/*
    数据层 · PLC（Modbus RTU over RS485）

    职责边界：
      本类只负责"把 PLC 的输入点读回来"（X 区位图），不做任何业务判断。
      "X1 有电 = 有工件"这种语义属于 ProbeDevice，"有工件就正转"属于业务层。

    数据来源：
      现场验证过的报文（见 /home/ztl/program/Check/read_water_level.cpp）：
        读 8 个点：01 01 04 00 00 08 3C FC
        应答：    01 01 01 <数据> <CRC低> <CRC高>
      X0 是数据 bit0，X1 是 bit1，X2 是 bit2。

    通信失败策略：
      串口打不开 / 应答超时 / CRC 错 → 保持上一次的位图、状态置 ERROR、
      按 5 秒节流打一条 WARN，**不退出进程**。因为探头掉线不应该让整机停摆，
      上层（InspectionFlow）会因长时间无信号进入超时故障并停电机。

    当前状态：
      通信部分为**真实实现**（可直接对接现场 485）；
      现场只需在 devices.json 填对 port / 站号 / 起始地址即可。
*/
class PlcDevice : public DeviceBase
{
public:
    PlcDevice(const DeviceSpec& config,
              NetworkGatewayService& gateway,
              FrameBuffer& frameBuffer,
              DeviceDataBuffer& dataBuffer);
    ~PlcDevice() override;

    static PlcDevice* from(DeviceBase* device);

    bool init() override;
    bool start() override;
    bool stop() override;
    bool poll() override;

    // X 点查询：index 0 = X0，1 = X1 ...；未读到过数据时返回 false
    bool bit(int index) const;
    // 已读到的点位个数（成功通信过一次后等于 coil_count）
    int  bitCount() const;

    // 通信是否正常（false = 串口打不开或连续超时）
    bool linked() const { return linked_; }

    // 仅供仿真/自检注入：直接把位图塞进来，等效于"读到了这些电平"
    void injectBits(const std::vector<bool>& bits);

private:
    bool openPort();
    void closePort();
    bool readOnce(std::vector<bool>& bits);
    void markFailure(const char* reason);

    int         fd_ = -1;
    bool        linked_ = false;
    bool        openedOnce_ = false;
    uint64_t    lastRetryMs_ = 0;
    uint64_t    lastWarnMs_  = 0;

    mutable std::mutex  bitsMutex_;
    std::vector<bool>   bits_;
};

} // namespace check

#endif // CHECK_DATA_DEVICE_PLC_DEVICE_H
