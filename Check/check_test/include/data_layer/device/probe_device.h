#ifndef CHECK_DATA_DEVICE_PROBE_DEVICE_H
#define CHECK_DATA_DEVICE_PROBE_DEVICE_H

#include <cstdint>
#include <string>

#include "data_layer/device/device_base.h"

namespace check
{

class PlcDevice;

/*
    数据层 · 探头（光电开关 / 接近开关）

    现场接线：探头接 PLC 的输入点（X 区），PLC 经 485 把 X 位图报给盒子。
    因此本类**不占串口**，只做三件事：
      1) 从所属 PLC 取指定点位（X1 / X2）的电平；
      2) 按 debounceMs 消抖，避免机械抖动造成多次"有件"；
      3) 统计上升沿次数（edges），供状态机识别"新的一次到达"。
         这一点很关键：不合格件退回时，入口处可能本来就有排队件，
         只看"电平为 1"会误判成"退回的件到了"，看上升沿才准确。

    依赖注入：
      PLC 对象由 DeviceManager 装配完成后通过 bind() 绑定，
      工厂不感知设备表，避免循环依赖。

    当前状态：
      逻辑为真实实现，信号来自 PlcDevice（串口读取已实现）。
      现场把 PLC 的 port/站号/点位配好即可工作，无需改本类。
*/
class ProbeDevice : public DeviceBase
{
public:
    ProbeDevice(const DeviceSpec& config,
                NetworkGatewayService& gateway,
                FrameBuffer& frameBuffer,
                DeviceDataBuffer& dataBuffer);

    static ProbeDevice* from(DeviceBase* device);

    bool init() override;
    bool start() override;
    bool poll() override;

    // 设备装配完成后由 DeviceManager 调用，绑定所属 PLC
    void bind(DeviceManager& manager) override;

    // 当前是否"有件"（已消抖）
    bool active() const { return active_; }
    // 上升沿累计次数（无件 → 有件 记一次）
    uint32_t edges() const { return edges_; }
    // 点位序号：X1 → 1
    int pointIndex() const { return pointIndex_; }
    const std::string& pointName() const { return config_.probe.point; }

protected:
    /*
        原始电平的采样入口（模板方法）。
        真实探头从所属 PLC 的 X 位图取；桩探头（--stub）从虚拟产线取。
        返回 false 表示"当前取不到信号"（未绑定 PLC / 链路异常），
        由 poll() 统一走告警分支，两种来源共用同一套消抖与边沿统计。

        —— 为什么要抽这一层：
        消抖、上升沿计数是探头的共性逻辑，不能因为换信号来源就复制一份，
        否则两套统计口径迟早不一致。
    */
    virtual bool sampleRaw(bool& level) const;

    // 链路是否正常（真实探头看 PLC 是否连接；桩恒为 true）
    virtual bool linkOk() const;

private:
    bool readRaw() const;

    PlcDevice*  plc_ = nullptr;
    int         pointIndex_ = -1;
    bool        active_ = false;        // 已消抖的稳定状态
    bool        candidate_ = false;     // 正在消抖的候选状态
    uint64_t    candidateSinceMs_ = 0;
    uint32_t    edges_ = 0;
    uint64_t    lastWarnMs_ = 0;
    bool        warnedNoPlc_ = false;
};

} // namespace check

#endif // CHECK_DATA_DEVICE_PROBE_DEVICE_H
