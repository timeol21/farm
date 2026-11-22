#ifndef CHECK_BUSINESS_INSPECTION_SERVICE_H
#define CHECK_BUSINESS_INSPECTION_SERVICE_H

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "business_layer/ai_service.h"
#include "common/contract/business_message.h"
#include "data_layer/database/inspection_record.h"
#include "data_layer/database/inspection_record_repository.h"
#include "data_layer/device/device_manager.h"

namespace check
{

class ConveyorDevice;
class DeviceBase;

/*
    业务层 · 检测流程服务（整条检测业务的唯一编排点）

    === 为什么单独成类 ===
    之前的 DeviceService 承担了"单设备动作"，检测流程只是其中一个函数，
    随着流程变长（送料→四机位拍照→识别→判定→入库→退料），必须独立出来，
    否则 DeviceService 会退化成上千行的过程式脚本。

    职责分工：
        InspectionService  编排"整个工件的检测流程"（本类）
        DeviceService      执行"单台设备的单次动作"（拍照、下发指令）
        AiService          单张图的识别
        ConveyorDevice     数据层的传输带驱动（只管转/停，不管转多久）
        InspectionRecordRepository  数据层的记录持久化（当前为内存桩）

    === 流程（状态机，串行执行，一次只检一个工件）===
        IDLE
         └─ 收到触发 → 取 conveyor 配置
        FEEDING   传送带正转 forward_ms，停，再等 settle_ms 停稳
        CAPTURING 按 inspect_order 逐机位：
                    开本机位的灯 → 等灯稳定 → 拍照 → 关灯 → 取帧
        INFERRING 每个机位的帧交给 AiService
        JUDGING   任一机位 NG 则整件 NG（judge 段阈值来自 ai.json）
        SAVING    记录写库（图片只存路径）
        RETURNING NG 或 auto_return=true → 传送带反转 reverse_ms 退料
        IDLE      等待下次触发（repeat_gap_ms 内不接受新触发）

    === 线程模型（重要）===
    流程里有大量"等时长"（送料 3 秒、拍照编码 0.6 秒），
    绝不能放在 web/mqtt 的收包线程里跑，也不能占用 TimerService 的调度线程。
    因此本类自带一个工作线程 + 请求队列：
        submit()  投递一次检测请求，立即返回（不阻塞调用方）
        runSync() 同步执行（自检/台架联调用，dryRun 时不真的等时长）

    === 待补充（当前为桩）===
      - ConveyorDevice 的 GPIO/PLC 驱动实现
      - 相机真实拍照（现在是 writeCommand("CAPTURE") + 读帧缓冲）
      - AiService 接 RKNN 外部进程，产出 result 图
      - 原图从 photo/raw 搬到 photo/archive
      - 真库实现替换 StubInspectionRecordRepository
*/
class InspectionService
{
public:
    struct Request
    {
        std::string workpieceId;        // 工件编号，可空
        std::string trigger = "internal"; // web / mqtt / plc / auto
        bool        dryRun  = false;    // true = 不真的等待（自检/台架）
    };

    InspectionService(DeviceManager& devices, AiService& ai);
    ~InspectionService();

    InspectionService(const InspectionService&) = delete;
    InspectionService& operator=(const InspectionService&) = delete;

    bool start();
    void stop();

    // 异步投递：入队后立即返回。队列满或未启动返回 false
    bool submit(const Request& request);

    // 从业务消息投递（大厅分发 cmd.inspect.start 走这里）
    //   payload.workpieceId 可空；payload.dryRun=true 表示不真等时长（自检用）
    bool submitCommand(const BusinessMessage& message);

    // 同步执行：给自检和台架联调用；正在忙时返回 false
    bool runSync(const Request& request);

    bool busy() const { return busy_.load(); }
    bool running() const { return running_.load(); }

    // 供界面/上报查询（透传给数据层仓储）
    bool recent(size_t limit, std::vector<InspectionRecord>& out) const;
    size_t recordCount() const;

    // 最近一次检测结论（界面刷新用）
    InspectionRecord lastRecord() const;

private:
    void loop();

    // 执行一次完整流程；返回 false 表示流程被中断或关键设备缺失
    bool execute(const Request& request);

    ConveyorDevice*          findConveyor();
    std::vector<DeviceBase*> orderedCameras() const;

    // 开/关某台相机对应的灯
    bool switchLight(DeviceBase* camera, bool on);

    // 触发拍照并等待帧就绪
    bool captureFrame(DeviceBase* camera, int timeoutMs, Frame& frame);

    // 可被 stop() 打断的等待
    bool sleepMs(int ms);

    std::string nextRecordId() const;
    std::string imagePath(const std::string& relBase,
                          const std::string& cameraDir,
                          const std::string& stem,
                          const char* ext) const;

    DeviceManager& devices_;
    AiService&     ai_;

    std::unique_ptr<InspectionRecordRepository> repo_;

    // 工作线程与请求队列
    std::thread              worker_;
    mutable std::mutex       mutex_;
    std::condition_variable  cond_;
    std::deque<Request>      queue_;
    std::atomic<bool>        running_{false};
    std::atomic<bool>        busy_{false};

    // 最近一次结果（供界面读取）
    mutable std::mutex mutexLast_;
    InspectionRecord   last_;

    uint64_t lastFinishMs_ = 0;   // 上一次检测结束时刻，用于 repeat_gap
};

} // namespace check

#endif // CHECK_BUSINESS_INSPECTION_SERVICE_H
