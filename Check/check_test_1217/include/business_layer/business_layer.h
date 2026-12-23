#ifndef CHECK_BUSINESS_LAYER_H
#define CHECK_BUSINESS_LAYER_H

#include <string>
#include <vector>

#include "business_layer/ai_service.h"
#include "business_layer/capture_service.h"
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

    /*
        单次拍照识别（无业务流程）：选一台启用的相机拍一张，交给 AI 识别并落盘。
        cameraId 传空 = 第一台可用相机。返回 true 表示拍照与识别都成功。
    */
    bool captureOnce(const std::string& cameraId);

    /*
        批量识别（--infer）：不使用相机，递归扫描 io.raw_dir（默认 photo/raw）
        下的所有图片（外部设备预拍、按机位放入 photo/raw/<机位>/...），按文件名顺序
        逐张交给 AI 识别并落盘。历史目录 photo/old_photo 不参与。
        positionFilter 非空时（--position <机位>）只扫描 io.raw_dir/<机位>/。
        结果路径镜像原图相对路径（扩展名跟随 io.result_format / io.result_defect_format，
        默认 .jpg，可配 .png）：
            photo/raw/<机位>/<子目录>/<名>.jpg
              → photo/result/<机位>/<子目录>/<名>.<调试图格式>
                photo/result_defect/<机位>/<子目录>/<名>.<客户图格式>
                photo/result_txt/<机位>/<子目录>/<名>.txt
        返回 true 表示至少有一张且全部识别成功。
    */
    bool inferBatch(const std::string& positionFilter = std::string());

private:
    void registerPeriodicTasks();

    // 收集所有串口相机的图片子目录名（front/back/left/right），供定时清理使用
    std::vector<std::string> cameraSubdirs() const;

    DeviceManager&  devices_;
    SecurityService security_;
    AiService       ai_;
    DeviceService   device_;
    CaptureService  capture_;
    CommandService  command_;
    HallService     hall_;
    TimerService    timer_;
    bool            started_ = false;
};

} // namespace check

#endif // CHECK_BUSINESS_LAYER_H
