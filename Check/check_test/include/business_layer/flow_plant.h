#ifndef CHECK_BUSINESS_FLOW_PLANT_H
#define CHECK_BUSINESS_FLOW_PLANT_H

#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include "business_layer/inspection_service.h"

namespace check
{

/*
    业务层 · 仿真产线（仅用于无硬件联调：`--flow-test`）

    为什么需要它：
      新流程是"探头信号驱动"的，没有 PLC 和电机时，状态机会永远停在 Idle，
      无法验证"送料 → 检测 → 合格送出 / 不合格退回 → 拿走 → 继续送下一件"。
      这里用一个一维位置模型代替真实机械，业务层通过 FlowDeps 拿到的信号
      与真实探头完全一致，不需要任何特判。

    模型（与现场一致：工件当质点，件距 = 探头间距）：
      - 归一化位置：0 = 入口探头 P1，1 = 检测位 P2，>1.35 = 已进检测箱；
      - 电机正转 pos += v·dt，反转 pos -= v·dt，停下不动；
      - 工件进入某探头窗口（±0.03，近似质点）即该探头有件；
      - **上料节拍按位移而不是按时间**：最新一件走过 1.0（正好一个件距）
        才在 x=0 放下一件 —— 这样才能复现"一件在 P2 时下一件正好在 P1"；
      - 反向退回的工件在入口停稳 2 秒后由"工作人员"拿走（模拟人工取件）；
      - 允许工件被反推到 x<0（负位置），不会消失，正转后可以再送回来。

    注意：本类只在 --flow-test 下实例化，生产路径不会创建它。
*/
class FlowPlant
{
public:
    FlowPlant();
    ~FlowPlant();

    void start();
    void stop();

    // 交给 InspectionService 的信号与动作实现
    InspectionService::FlowDeps deps();

    void setTargetPieces(int count) { target_ = count; }
    int  produced() const { return produced_.load(); }
    int  intoBox() const { return intoBox_.load(); }
    int  takenAway() const { return takenAway_.load(); }
    bool done() const { return done_.load(); }

private:
    struct Piece
    {
        double  position       = 0.0;
        bool    reachedStation = false;   // 到过检测位（区分"排队件"与"退回件"）
        int64_t stopSinceMs    = 0;
    };

    void loop();
    void step(double dtSeconds);

    bool inletActive() const;
    bool stationActive() const;

    mutable std::mutex    mutex_;
    std::vector<Piece>    pieces_;
    std::atomic<int>      motor_{0};
    std::atomic<uint32_t> inletEdges_{0};
    std::atomic<uint32_t> stationEdges_{0};
    bool                  prevInlet_   = false;
    bool                  prevStation_ = false;

    std::thread           thread_;
    std::atomic<bool>     running_{false};

    std::atomic<int>      target_{4};
    std::atomic<int>      produced_{0};
    std::atomic<int>      intoBox_{0};
    std::atomic<int>      takenAway_{0};
    std::atomic<bool>     done_{false};

    int64_t lastTakeMs_ = 0;   // 上次人工取件时刻：取件后留一小段空窗再上料
};

} // namespace check

#endif // CHECK_BUSINESS_FLOW_PLANT_H
