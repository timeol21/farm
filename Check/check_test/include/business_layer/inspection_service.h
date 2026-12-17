#ifndef CHECK_BUSINESS_INSPECTION_SERVICE_H
#define CHECK_BUSINESS_INSPECTION_SERVICE_H

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "business_layer/ai_service.h"
#include "business_layer/inspection_flow.h"
#include "common/contract/business_message.h"
#include "data_layer/database/inspection_record.h"
#include "data_layer/database/inspection_record_repository.h"
#include "data_layer/device/device_manager.h"

namespace check
{

class ConveyorDevice;
class DeviceBase;
class ProbeDevice;

/*
    业务层 · 检测流程服务（整条检测业务的唯一编排点）

    === 两条入口 ===
    1) 自动流程（默认，探头触发式）：
         PLC(485) → 探头 X1/X2 → InspectionFlow 状态机 → 传输带 + 四相机 + AI + 入库
       由本类的流程线程常驻驱动，节拍由 system.json 的 flow.tick_ms 控制。
    2) 单次检测（--inspect / 自检）：
         runSync() 同步跑一遍"送料 → 拍照 → 判定 → 退料"，用于台架验证。

    职责分工：
        InspectionFlow     纯状态机（两个探头信号 → 正转/反转/停 + 何时拍照）
        InspectionService  把状态机的"意图"落到设备上，并执行拍照判定（本类）
        DeviceService      单台设备的单次动作
        AiService          单张图的识别
        ConveyorDevice     传输带驱动（只管转/停，不管转多久）
        ProbeDevice        探头采样（消抖 + 上升沿计数）
        PlcDevice          485 报文收发（Modbus RTU）
        InspectionRecordRepository  记录持久化（当前为内存桩）

    === 流程（一次只处理一个工件）===
        P1 有件 → 正转送料 → P2 有件 → 停 → 四机位轮流拍照 → 判定
          ├ 合格 → 正转送入检测箱 → 后面有件就继续送 → 无件回空闲
          └ 不合格 → 反转退回 → P1 到件停 → 等工作人员拿走
                     → 拿走确认后正转，把排队件送到 P2 继续检测

    === 线程模型 ===
    流程里有大量"等时长"（送料、停稳、拍照），因此在独立线程里跑，
    绝不占用 web/mqtt 收包线程或定时器线程。stop() 会打断等待并停电机。

    === 待补充（当前为桩）===
      - ConveyorDevice 的 GPIO/PLC 驱动实现（正转/反转/停目前只打日志）
*/
class InspectionService
{
public:
    struct Request
    {
        std::string workpieceId;          // 工件编号，可空
        std::string trigger = "internal"; // web / mqtt / plc / auto
        bool        dryRun  = false;      // true = 不真的等待（自检/台架）
    };

    /*
        流程信号与动作的注入点。
        生产环境不注入，由本类按配置绑定 ProbeDevice / ConveyorDevice；
        自检与 --flow-test 用仿真产线替换，从而在没有 PLC 与电机的情况下
        也能把整条状态机跑一遍。
    */
    struct FlowDeps
    {
        std::function<bool(const char*)>     probeActive;  // 入参 "inlet" / "station"
        std::function<uint32_t(const char*)> probeEdges;
        std::function<bool(int)>             motion;       // 1 正转 / -1 反转 / 0 停
    };

    InspectionService(DeviceManager& devices, AiService& ai);
    ~InspectionService();

    InspectionService(const InspectionService&) = delete;
    InspectionService& operator=(const InspectionService&) = delete;

    bool start();
    void stop();

    // 异步投递：入队后立即返回。自动流程开启时会被拒绝（避免两套流程抢设备）
    bool submit(const Request& request);

    // 从业务消息投递（大厅分发 cmd.inspect.start 走这里）
    bool submitCommand(const BusinessMessage& message);

    // 同步执行一次单件检测（送料→拍照→判定→退料）；自动流程在跑时返回 false
    bool runSync(const Request& request);

    bool busy() const { return busy_.load(); }
    bool running() const { return running_.load(); }

    // ---- 自动流程 ----
    bool autoFlow() const { return autoFlow_; }
    InspectionFlow::State flowState() const;

    // 仿真注入：设置后流程信号与电机动作都走注入实现（--flow-test / 自检）
    void setFlowDeps(const FlowDeps& deps);
    void setFlowDryRun(bool dryRun) { flowDryRun_.store(dryRun); }

    /*
        仿真判定注入：每第 n 件强制判 NG（0 = 关闭，用真实 AI 结果）。
        仅在 dryRun 下生效，供 --flow-test 覆盖"合格送出 / 不合格退回"两条分支；
        生产运行时恒为 0，不参与任何判定。
    */
    void setSimNgEvery(int n) { simNgEvery_.store(n); }

    // 供界面/上报查询（透传给数据层仓储）
    bool recent(size_t limit, std::vector<InspectionRecord>& out) const;
    size_t recordCount() const;

    // 最近一次检测结论（界面刷新用）
    InspectionRecord lastRecord() const;

private:
    void loop();          // 手动请求线程（自动流程关闭时使用）
    void flowLoop();      // 自动流程线程

    // 同步跑一次单件流程（送料 + 拍照判定 + 退料）
    bool execute(const Request& request);

    // 四机位轮流拍照 → AI → 判定 → 入库；整件合格返回 true
    bool inspectStation(InspectionRecord& record, bool dryRun);

    InspectionFlow::Config flowConfig();
    void                   applyMotion(int motion, int& lastMotion);

    ConveyorDevice*          findConveyor();
    ProbeDevice*             findProbe(const std::string& preferId, int fallbackOrder);
    std::vector<DeviceBase*> orderedCameras() const;

    bool switchLight(DeviceBase* camera, bool on);
    bool captureFrame(DeviceBase* camera, int timeoutMs, Frame& frame);

    bool sleepMs(int ms);

    std::string nextRecordId() const;
    std::string nextFlowWorkpieceId();
    std::string imagePath(const std::string& relBase,
                          const std::string& cameraDir,
                          const std::string& stem,
                          const char* ext) const;

    DeviceManager& devices_;
    AiService&     ai_;

    std::unique_ptr<InspectionRecordRepository> repo_;

    // 手动请求线程与队列
    std::thread              worker_;
    mutable std::mutex       mutex_;
    std::condition_variable  cond_;
    std::deque<Request>      queue_;
    std::atomic<bool>        running_{false};
    std::atomic<bool>        busy_{false};

    // 自动流程
    InspectionFlow        flow_;
    mutable std::mutex    flowMutex_;      // 保护 flow_ 的读取（供状态接口）
    std::thread           flowThread_;
    std::atomic<bool>     flowThreadRunning_{false};
    std::atomic<bool>     flowDryRun_{false};
    bool                  autoFlow_ = true;

    std::string conveyorId_;
    std::string inletProbeId_;
    std::string stationProbeId_;

    FlowDeps deps_;
    bool     depsInjected_ = false;

    // 最近一次结果（供界面读取）
    mutable std::mutex mutexLast_;
    InspectionRecord   last_;

    std::atomic<unsigned> flowSeq_{0};
    std::atomic<int>      simNgEvery_{0};
    std::atomic<unsigned> inspectSeq_{0};
    uint64_t              lastFinishMs_ = 0;
};

} // namespace check

#endif // CHECK_BUSINESS_INSPECTION_SERVICE_H
