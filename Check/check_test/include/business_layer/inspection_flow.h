#ifndef CHECK_BUSINESS_INSPECTION_FLOW_H
#define CHECK_BUSINESS_INSPECTION_FLOW_H

#include <cstdint>

namespace check
{

/*
    业务层 · 自动检测流程状态机（纯逻辑，无设备、无线程、无 IO）

    ── 模型：工件当质点，件距 = 探头间距 ──
    现场几何是"第一件到 P2 时，第二件正好到 P1"，即件距与两个探头间距相等。
    这个条件下两个探头的电平恒等（P1 ≡ P2），电平本身说明不了"检测位上是谁"，
    能说明身份的只有一个事件：**P2 的上升沿 = 又一件到了检测位**。
    所以本类只认三样东西：
        1) 电平        有件 / 无件（用于上电时工件已在位、以及区分"卡料"与"线空"）
        2) 上升沿计数  一次新的到达（身份的唯一依据）
        3) 时间        节拍兜底（一个件距的时间 ≈ conveyor.forward_ms）

    工件长度、件与件的空档宽度都不参与判断，全部由上升沿替代。

    ── 状态与转移 ──

        Idle          空闲
          ├ P2 有件（上电/复位时工件已在检测位）──► Inspecting
          └ P1 有件 ──► Feeding（正转）

        Feeding       正转送料
          ├ P2 上升沿 或 P2 有件 ──► Inspecting（停电机，交给业务层拍照）
          └ 超时      ──► Fault

        Inspecting    业务层执行"四机位拍照 → AI → 判定 → 入库"，本类等结果
          ├ 合格   ──► Ejecting
          └ 不合格 ──► Returning

        Ejecting      正转把合格件送进检测箱，等下一件的上升沿
          ├ P2 上升沿（下一件到了）──► Inspecting，直接检下一件
          ├ 超时且 P2 为空         ──► Idle（线上没后续件了）
          └ 超时但 P2 仍被占       ──► Fault（件没送出去，卡料）
          注意：**不能**在"P2 变低"时就停——那是空档经过探头的瞬间，
          下一件还夹在两个探头之间，此时停带会把整条线卡死。

        Returning     反转退料
          ├ P1 上升沿（退回件到入口）         ──► WaitRemoval（停）
          ├ P1 一直有件且已转够 reverseMinMs  ──► WaitRemoval（停，防止挤压）
          └ 超时 ──► Fault

        WaitRemoval   停着等工作人员拿走不合格件
          ├ P1 无件持续 removalConfirmMs ──► Recovering（正转）
          ├ P1 出现新的上升沿（后件顶上）──► Recovering
          └ 一直有件（没人来）──► 保持等待，不判故障

        Recovering    正转把排队件送到检测位
          ├ P2 上升沿 ──► Inspecting
          └ 超时无件  ──► Idle

        Fault         故障：立即停电机，faultRecoverMs 后自动回 Idle
*/
class InspectionFlow
{
public:
    enum class State
    {
        Idle = 0,
        Feeding,
        Inspecting,
        Ejecting,
        Returning,
        WaitRemoval,
        Recovering,
        Fault
    };

    struct Config
    {
        int forwardTimeoutMs = 8000;    // 入口 → 检测位的最长等待
        int reverseTimeoutMs = 8000;    // 反转退料的最长等待
        int ejectTimeoutMs   = 8000;    // 合格件送出后等下一件的上限
        int removalConfirmMs = 800;     // 入口无件持续多久算"已拿走"
        int reverseMinMs     = 3000;    // 反转最少持续时间（≈ 一个件距的行程）
        int faultRecoverMs   = 5000;    // 故障自复位等待
    };

    struct Input
    {
        bool     inlet        = false;   // P1 有件（已消抖）
        bool     station      = false;   // P2 有件（已消抖）
        uint32_t inletEdges   = 0;       // P1 上升沿累计
        uint32_t stationEdges = 0;       // P2 上升沿累计（识别"新件到达"的唯一依据）
        uint64_t nowMs        = 0;
    };

    struct Output
    {
        int  motion          = 0;        // 1 正转 / -1 反转 / 0 停
        bool startInspection = false;    // 本次需要业务层执行一次拍照判定
        bool alarm           = false;    // 需要上报（进入故障的瞬间）
        bool stateChanged    = false;
    };

    // 推进一步；调用方按固定节拍（默认 20 ms）反复调用
    Output tick(const Input& in, const Config& cfg);

    // 业务层拍照判定结束后回调；不合格进退回流程
    void onInspectionDone(bool qualified, uint64_t nowMs);

    // 强制回到空闲（人工复位 / 流程重启）
    void reset(uint64_t nowMs);

    State state() const { return state_; }
    const char* stateName() const { return name(state_); }
    static const char* name(State state);

private:
    void enter(State next, uint64_t now);

    State    state_        = State::Idle;
    uint64_t stateSinceMs_ = 0;

    // 边沿基线：进入某个状态时的累计值，用于识别"之后新出现的一次到达"
    uint32_t edgeBase_        = 0;   // 对应 inletEdges
    uint32_t stationEdgeBase_ = 0;   // 对应 stationEdges

    // WaitRemoval 的"无件持续计时"
    bool     clearPending_ = false;
    uint64_t clearSinceMs_ = 0;

    Input    lastInput_;
};

} // namespace check

#endif // CHECK_BUSINESS_INSPECTION_FLOW_H
