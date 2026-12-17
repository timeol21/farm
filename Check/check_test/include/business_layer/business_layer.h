#ifndef CHECK_BUSINESS_LAYER_H
#define CHECK_BUSINESS_LAYER_H

#include <memory>
#include <string>
#include <vector>

#include "business_layer/ai_service.h"
#include "business_layer/command_service.h"
#include "business_layer/device_service.h"
#include "business_layer/hall_service.h"
#include "business_layer/inspection_service.h"
#include "business_layer/security_service.h"
#include "common/timer/timer_service.h"

namespace check
{

class DeviceManager;
class FlowPlant;

/*
    业务层 · 层聚合入口
    职责：对外只暴露 init / start / stop，
          内部装配「大厅 → 安全 → 场景 / 指令 / AI」的服务链，
          并注册本层的周期任务（心跳上报等）。
    约束：只依赖 common 与数据层；不引用表现层任何类型。
    对外出口：hall()，表现层通过它把业务消息送入业务链路。
*/
class BusinessLayer
{
public:
    explicit BusinessLayer(DeviceManager& devices);
    ~BusinessLayer();

    BusinessLayer(const BusinessLayer&) = delete;
    BusinessLayer& operator=(const BusinessLayer&) = delete;

    bool init();
    bool start();
    void stop();

    /*
        现场验证入口（--inspect）：同步跑一次完整检测流程，跑完即返回。
        与正常运行的唯一区别是"调用方在等结果"，流程本身完全一致：
        真送料、真拍照、真推理、真落盘、真入库。
    */
    bool inspectOnce(bool dryRun);

    /*
        无硬件联调入口（--flow-test）：
        用仿真产线（FlowPlant）代替 PLC 探头与电机，把"上料→检测→合格送出 /
        不合格退回→人工拿走→继续"整条流程跑若干件，跑完或超时返回。
        返回 true 表示目标件数全部走完。
    */
    bool flowTest(int maxSeconds);

    HallService& hall() { return hall_; }

private:
    void registerPeriodicTasks();

    // 收集所有串口相机的图片子目录名（front/back/left/right），供定时清理使用
    std::vector<std::string> cameraSubdirs() const;

    DeviceManager&  devices_;
    SecurityService security_;
    AiService       ai_;
    DeviceService   device_;
    CommandService  command_;
    InspectionService inspection_;   // 依赖 device_ 之后，因为它要用 devices_ 与 ai_
    HallService     hall_;
    TimerService    timer_;
    std::unique_ptr<FlowPlant> plant_;   // 仅 --flow-test 时存在
    bool            started_ = false;
};

} // namespace check

#endif // CHECK_BUSINESS_LAYER_H
