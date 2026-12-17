#include "business_layer/flow_plant.h"

#include <chrono>

#include "common/log/logger.h"

namespace check
{

namespace
{
// 传送带线速度（归一化位置/秒）：0 → 1 约 1.8 秒，接近现场 forward_ms=3000 的节拍
const double kSpeed = 0.55;

// 探头窗口半宽：取小值，让工件近似"质点"，与现场"件距 = 探头间距"的模型一致
const double kProbeHalfWidth = 0.03;

// 探头位置：入口 0，检测位 1（两者间距就是件距）
const double kInletCenter   = 0.0;
const double kStationCenter = 1.0;

// 位置越界即视为"已进检测箱"
const double kBoxPosition = 1.35;

// 允许工件被反推到负位置（最多约 2 个件距）而不消失，正转后还能送回来
const double kBackLimit = -20.0;

// 工作人员拿走退回件所需时间
const int64_t kOperatorTakeMs = 2000;

/*
    取件后的上料空窗。
    纯仿真需要：人工拿走后如果同一拍就在入口生成新件，入口电平不会回落，
    "拿走确认"和"新的一次到达"都拿不到事件。真机上料有输送机构，不会瞬移，
    这段空窗就是对它的近似。
*/
const int64_t kSpawnHoldMs = 900;
} // namespace

FlowPlant::FlowPlant()
{
}

FlowPlant::~FlowPlant()
{
    stop();
}

void FlowPlant::start()
{
    if (running_.exchange(true))
    {
        return;
    }
    thread_ = std::thread(&FlowPlant::loop, this);
    LOG_INFO("[仿真] 产线启动：目标 %d 件，件距=探头间距，速度 %.2f 位置/秒",
             target_.load(), kSpeed);
}

void FlowPlant::stop()
{
    if (!running_.exchange(false))
    {
        return;
    }
    if (thread_.joinable())
    {
        thread_.join();
    }
    LOG_INFO("[仿真] 产线停止：上料 %d / 进箱 %d / 拿走 %d",
             produced_.load(), intoBox_.load(), takenAway_.load());
}

InspectionService::FlowDeps FlowPlant::deps()
{
    InspectionService::FlowDeps deps;

    deps.probeActive = [this](const char* who) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (who != nullptr && who[0] == 's')
        {
            return stationActive();
        }
        return inletActive();
    };

    // 两个探头各自独立计数，和真实 ProbeDevice::edges() 语义一致
    deps.probeEdges = [this](const char* who) {
        if (who != nullptr && who[0] == 's')
        {
            return stationEdges_.load();
        }
        return inletEdges_.load();
    };

    deps.motion = [this](int motion) {
        motor_.store(motion);
        LOG_INFO("[仿真] 电机 → %s", motion > 0 ? "正转" : (motion < 0 ? "反转" : "停止"));
        return true;
    };

    return deps;
}

bool FlowPlant::inletActive() const
{
    for (size_t i = 0; i < pieces_.size(); ++i)
    {
        const double d = pieces_[i].position - kInletCenter;
        if (d >= -kProbeHalfWidth && d <= kProbeHalfWidth)
        {
            return true;
        }
    }
    return false;
}

bool FlowPlant::stationActive() const
{
    for (size_t i = 0; i < pieces_.size(); ++i)
    {
        const double d = pieces_[i].position - kStationCenter;
        if (d >= -kProbeHalfWidth && d <= kProbeHalfWidth)
        {
            return true;
        }
    }
    return false;
}

void FlowPlant::loop()
{
    using clock = std::chrono::steady_clock;
    clock::time_point last = clock::now();

    while (running_.load())
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

        const clock::time_point now = clock::now();
        double dt = std::chrono::duration<double>(now - last).count();
        last = now;
        if (dt <= 0.0)
        {
            continue;
        }
        if (dt > 0.2)
        {
            dt = 0.2;   // 单步上限，避免抖动时工件瞬移
        }

        step(dt);
    }
}

void FlowPlant::step(double dt)
{
    std::lock_guard<std::mutex> lock(mutex_);

    const int     motor = motor_.load();
    const int64_t now   = (int64_t)(nowMs());

    // 1) 按电机方向移动工件
    if (motor != 0)
    {
        for (size_t i = 0; i < pieces_.size(); ++i)
        {
            pieces_[i].position += motor * kSpeed * dt;
            if (pieces_[i].position < kBackLimit)
            {
                pieces_[i].position = kBackLimit;
            }
        }
    }

    // 2) 进入检测箱的工件出模型
    for (size_t i = 0; i < pieces_.size();)
    {
        if (pieces_[i].position > kBoxPosition)
        {
            pieces_.erase(pieces_.begin() + (long)i);
            intoBox_.fetch_add(1);
            LOG_INFO("[仿真] 工件进箱（累计 %d）", intoBox_.load());
            continue;
        }
        ++i;
    }

    // 3) 工作人员拿走退回件：停着的、到过检测位的、正压在入口探头上的
    for (size_t i = 0; i < pieces_.size();)
    {
        Piece& p = pieces_[i];
        const double dIn = p.position - kInletCenter;
        if (motor == 0 && p.reachedStation &&
            dIn >= -kProbeHalfWidth && dIn <= kProbeHalfWidth)
        {
            if (p.stopSinceMs == 0)
            {
                p.stopSinceMs = now;
            }
            else if (now - p.stopSinceMs >= kOperatorTakeMs)
            {
                pieces_.erase(pieces_.begin() + (long)i);
                takenAway_.fetch_add(1);
                lastTakeMs_ = now;
                prevInlet_  = false;    // 入口已空，后续上料要重新算上升沿
                LOG_INFO("[仿真] 工作人员拿走不合格件（累计 %d）", takenAway_.load());
                continue;
            }
        }
        else
        {
            p.stopSinceMs = 0;
        }
        ++i;
    }

    // 4) 标记"到过检测位"，供第 3 步区分排队件与退回件
    for (size_t i = 0; i < pieces_.size(); ++i)
    {
        if (pieces_[i].position >= kStationCenter - kProbeHalfWidth)
        {
            pieces_[i].reachedStation = true;
        }
    }

    // 5) 上料：按位移节拍放料 —— 最新一件的头到检测位那一刻，在入口生成下一件。
    //    这正是现场"第一件到 P2 时第二件正好到 P1"的几何（件距 = 探头间距），
    //    也是旧实现会停死的那个工况，必须在这里被复现出来。
    const bool spawnHoldOver =
        (lastTakeMs_ == 0) || (now - lastTakeMs_ >= kSpawnHoldMs);
    const bool pitchCleared =
        pieces_.empty() ||
        (pieces_.back().position >= kStationCenter - kProbeHalfWidth);

    if (pitchCleared && spawnHoldOver && produced_.load() < target_.load())
    {
        Piece piece;
        piece.position = kInletCenter;
        pieces_.push_back(piece);
        produced_.fetch_add(1);
        LOG_INFO("[仿真] 上料第 %d 件", produced_.load());
    }

    // 6) 两个探头各自统计上升沿（与真实探头的语义一致）
    const bool inlet = inletActive();
    if (inlet && !prevInlet_)
    {
        inletEdges_.fetch_add(1);
    }
    prevInlet_ = inlet;

    const bool station = stationActive();
    if (station && !prevStation_)
    {
        stationEdges_.fetch_add(1);
    }
    prevStation_ = station;

    // 7) 结束条件：全部上完且传送带上没有工件
    if (produced_.load() >= target_.load() && pieces_.empty())
    {
        done_.store(true);
    }
}

} // namespace check
