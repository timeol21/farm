#ifndef CHECK_BUSINESS_LAYER_H
#define CHECK_BUSINESS_LAYER_H

#include <string>
#include <vector>

#include "business_layer/ai_service.h"
#include "business_layer/command_service.h"
#include "business_layer/hall_service.h"
#include "business_layer/device_service.h"
#include "business_layer/security_service.h"
#include "common/timer/timer_service.h"

namespace check
{

class DeviceManager;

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
    HallService     hall_;
    TimerService    timer_;
    bool            started_ = false;
};

} // namespace check

#endif // CHECK_BUSINESS_LAYER_H
