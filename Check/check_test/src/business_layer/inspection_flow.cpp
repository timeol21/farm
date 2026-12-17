#include "business_layer/inspection_flow.h"

namespace check
{

const char* InspectionFlow::name(State state)
{
    switch (state)
    {
        case State::Idle:        return "IDLE";
        case State::Feeding:     return "FEEDING";
        case State::Inspecting:  return "INSPECTING";
        case State::Ejecting:    return "EJECTING";
        case State::Returning:   return "RETURNING";
        case State::WaitRemoval: return "WAIT_REMOVAL";
        case State::Recovering:  return "RECOVERING";
        case State::Fault:       return "FAULT";
    }
    return "UNKNOWN";
}

void InspectionFlow::enter(State next, uint64_t now)
{
    state_        = next;
    stateSinceMs_ = now;
    clearPending_ = false;

    // 基线统一在这里刷新：之后任何一次上升沿都算"进入本状态之后的新到达"。
    // 这样每个状态只关心"从我这开始有没有新件来"，不用各处手写基线。
    edgeBase_        = lastInput_.inletEdges;
    stationEdgeBase_ = lastInput_.stationEdges;
}

void InspectionFlow::reset(uint64_t nowMs)
{
    lastInput_ = Input();
    enter(State::Idle, nowMs);
}

InspectionFlow::Output InspectionFlow::tick(const Input& in, const Config& cfg)
{
    Output out;
    lastInput_ = in;

    const uint64_t elapsed = (in.nowMs >= stateSinceMs_) ? (in.nowMs - stateSinceMs_) : 0;
    const bool newAtStation = (in.stationEdges != stationEdgeBase_);
    const bool newAtInlet   = (in.inletEdges != edgeBase_);

    switch (state_)
    {
        case State::Idle:
        {
            // 上电或故障复位时工件可能已经停在检测位：看电平，此时没有上升沿可等
            if (in.station)
            {
                enter(State::Inspecting, in.nowMs);
                out.motion          = 0;
                out.startInspection = true;
                out.stateChanged    = true;
            }
            else if (in.inlet)
            {
                enter(State::Feeding, in.nowMs);
                out.motion       = 1;
                out.stateChanged = true;
            }
            break;
        }

        case State::Feeding:
        {
            // 上升沿优先；电平兜底（进状态时件已经压在探头上的情形）
            if (newAtStation || in.station)
            {
                enter(State::Inspecting, in.nowMs);
                out.motion          = 0;
                out.startInspection = true;
                out.stateChanged    = true;
            }
            else if (elapsed > (uint64_t)cfg.forwardTimeoutMs)
            {
                enter(State::Fault, in.nowMs);
                out.motion       = 0;
                out.alarm        = true;
                out.stateChanged = true;
            }
            else
            {
                out.motion = 1;
            }
            break;
        }

        case State::Inspecting:
        {
            // 电机保持停止，等 onInspectionDone
            out.motion = 0;
            break;
        }

        case State::Ejecting:
        {
            if (newAtStation)
            {
                // 空档已经过去，又一件的头到了检测位：这就是"下一件"，直接进检测
                enter(State::Inspecting, in.nowMs);
                out.motion          = 0;
                out.startInspection = true;
                out.stateChanged    = true;
            }
            else if (elapsed > (uint64_t)cfg.ejectTimeoutMs)
            {
                // 等满一个节拍也没等到新件：分两种情况
                //   P2 为空  → 线上没有后续件了，正常收尾
                //   P2 仍被占 → 件没被送出去（卡料），必须报警
                if (in.station)
                {
                    enter(State::Fault, in.nowMs);
                    out.motion       = 0;
                    out.alarm        = true;
                    out.stateChanged = true;
                }
                else
                {
                    enter(State::Idle, in.nowMs);
                    out.motion       = 0;
                    out.stateChanged = true;
                }
            }
            else
            {
                // 只正转，绝不在"P2 变低"的瞬间停：那一刻下一件还夹在两个探头之间
                out.motion = 1;
            }
            break;
        }

        case State::Returning:
        {
            // 退料到位判据（两条任一满足）：
            //   1) P1 出现新的上升沿 —— 退回件刚到入口；
            //   2) P1 本来就有件（上游一直在供料），且已转够 reverseMinMs —— 不能再退，否则挤压。
            const bool arrivedByEdge   = in.inlet && newAtInlet;
            const bool blockedByQueue  = in.inlet && (elapsed >= (uint64_t)cfg.reverseMinMs);

            if (arrivedByEdge || blockedByQueue)
            {
                enter(State::WaitRemoval, in.nowMs);
                out.motion       = 0;
                out.stateChanged = true;
            }
            else if (elapsed > (uint64_t)cfg.reverseTimeoutMs)
            {
                enter(State::Fault, in.nowMs);
                out.motion       = 0;
                out.alarm        = true;
                out.stateChanged = true;
            }
            else
            {
                out.motion = -1;
            }
            break;
        }

        case State::WaitRemoval:
        {
            out.motion = 0;

            // 1) 出现新的上升沿：不合格件被拿走，后面的排队件顶上来了
            if (newAtInlet)
            {
                enter(State::Recovering, in.nowMs);
                out.motion       = 1;
                out.stateChanged = true;
                break;
            }

            // 2) 一直无件并持续够久：工作人员已拿走，且后面没有排队件
            if (!in.inlet)
            {
                if (!clearPending_)
                {
                    clearPending_ = true;
                    clearSinceMs_ = in.nowMs;
                }
                if (in.nowMs - clearSinceMs_ >= (uint64_t)cfg.removalConfirmMs)
                {
                    enter(State::Recovering, in.nowMs);
                    out.motion       = 1;
                    out.stateChanged = true;
                }
            }
            else
            {
                clearPending_ = false;
            }
            // 一直有件时保持等待，不报警也不进故障：现场可能只是还没人来
            break;
        }

        case State::Recovering:
        {
            if (newAtStation || in.station)
            {
                enter(State::Inspecting, in.nowMs);
                out.motion          = 0;
                out.startInspection = true;
                out.stateChanged    = true;
            }
            else if (elapsed > (uint64_t)cfg.forwardTimeoutMs)
            {
                // 送了一段仍没有件：后面确实没活了，回空闲等下一件
                enter(State::Idle, in.nowMs);
                out.motion       = 0;
                out.stateChanged = true;
            }
            else
            {
                out.motion = 1;
            }
            break;
        }

        case State::Fault:
        {
            out.motion = 0;
            if (elapsed > (uint64_t)cfg.faultRecoverMs)
            {
                enter(State::Idle, in.nowMs);
                out.stateChanged = true;
            }
            break;
        }
    }

    return out;
}

void InspectionFlow::onInspectionDone(bool qualified, uint64_t nowMs)
{
    if (state_ != State::Inspecting)
    {
        return;
    }

    // enter() 会把两条边沿基线都刷新到当前值，Ejecting/Returning 之后
    // 看到的任何上升沿都是"这件之后的新到达"，不需要额外记录。
    enter(qualified ? State::Ejecting : State::Returning, nowMs);
}

} // namespace check
