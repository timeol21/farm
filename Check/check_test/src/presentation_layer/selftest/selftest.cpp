#include "presentation_layer/selftest/selftest.h"

#include <chrono>
#include <string>
#include <thread>

#include "business_layer/hall_service.h"
#include "business_layer/inspection_flow.h"
#include "data_layer/device/line_sim.h"
#include "common/config/config_manager.h"
#include "common/contract/business_message.h"
#include "common/log/logger.h"
#include "presentation_layer/codec/message_codec.h"
#include "presentation_layer/router/web_router.h"
#include "nlohmann/json.hpp"

namespace check
{

namespace
{
int g_flowFail = 0;

void expect(bool condition, const char* what)
{
    if (!condition)
    {
        LOG_ERROR("自检失败(流程状态机): %s", what);
        ++g_flowFail;
    }
}
} // namespace

int SelfTest::checkFlowMachine()
{
    g_flowFail = 0;

    // 时间参数取小值，便于用手工时间轴推进
    InspectionFlow::Config cfg;
    cfg.forwardTimeoutMs = 1000;
    cfg.reverseTimeoutMs = 1000;
    cfg.ejectTimeoutMs   = 1000;
    cfg.removalConfirmMs = 100;
    cfg.reverseMinMs     = 100;
    cfg.faultRecoverMs   = 500;

    uint64_t t = 1000;
    InspectionFlow flow;

    InspectionFlow::Input in;
    in.nowMs = t;

    // 1) 空闲 + 入口有件 → 正转送料
    in.inlet = true; in.inletEdges = 1; in.station = false;
    InspectionFlow::Output out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Feeding && out.motion == 1,
           "P1 有件应正转送料");

    // 2) P2 上升沿 → 停电机并开始拍照
    t += 200; in.nowMs = t; in.station = true; in.stationEdges = 1;
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Inspecting &&
           out.startInspection && out.motion == 0,
           "P2 上升沿应停电机并触发拍照");

    // 3) 合格 → 进送出状态并正转
    flow.onInspectionDone(true, t);
    expect(flow.state() == InspectionFlow::State::Ejecting, "合格件应进入送出状态");
    t += 100; in.nowMs = t;
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Ejecting && out.motion == 1,
           "合格件应正转送出");

    // 4) 关键回归：合格件还在检测位（P2 仍为高）时不能停
    t += 100; in.nowMs = t;
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Ejecting && out.motion == 1,
           "P2 仍被占时应继续正转，不能当新件");

    // 5) 关键回归：空档经过探头（P2 变低、P1 也低）时仍不能停。
    //    旧实现在这里判"P2 释放且 P1 无件"→ 回 Idle 停带，会把下一件卡在两探头之间。
    t += 100; in.nowMs = t; in.station = false; in.inlet = false;
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Ejecting && out.motion == 1,
           "空档经过探头时应继续正转，不能停带（否则整线卡死）");

    // 6) 下一件的 P2 上升沿 = 身份确定的新件 → 直接进检测
    t += 100; in.nowMs = t; in.station = true; in.stationEdges = 2;
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Inspecting && out.startInspection,
           "下一件到达应再次拍照");

    // 7) 送出超时且 P2 为空 → 线上没后续件，回空闲
    flow.onInspectionDone(true, t);
    in.station = false; t += 1200; in.nowMs = t;
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Idle, "送出超时且检测位为空应回空闲");

    // 8) 上电/复位时工件已在检测位（无上升沿）→ 也要能检
    t += 100; in.nowMs = t; in.station = true; in.stationEdges = 3;
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Inspecting && out.startInspection,
           "上电时检测位已有件应直接开始检测");

    // 9) 不合格 → 反转退回
    flow.onInspectionDone(false, t);
    in.station = false; t += 100; in.nowMs = t;
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Returning && out.motion == -1,
           "不合格件应反转退回");

    // 10) 退回件到入口（P1 上升沿）→ 停车等取件
    in.inlet = true; in.inletEdges = 2; t += 200; in.nowMs = t;
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::WaitRemoval && out.motion == 0,
           "退回件到达入口应停车等取件");

    // 11) 取走（无件持续够久）→ 继续正转（第一拍开始计时，第二拍才认账）
    in.inlet = false; t += 60; in.nowMs = t;
    flow.tick(in, cfg);
    t += 150; in.nowMs = t;
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Recovering && out.motion == 1,
           "取走后应继续正转");

    // 12) 恢复送料后下一件到检测位 → 再次拍照
    in.station = true; in.stationEdges = 4; t += 300; in.nowMs = t;
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Inspecting && out.startInspection,
           "恢复送料后下一件应再次拍照");

    // 13) 边界：退回时入口一直有件、且无新上升沿 → 转够 reverseMinMs 就停，不能一直反转
    flow.reset(t);
    in.inlet = true; in.inletEdges = 9; in.station = false; in.stationEdges = 9;
    t += 100; in.nowMs = t;
    flow.tick(in, cfg);
    in.station = true; in.stationEdges = 10; t += 100; in.nowMs = t;
    flow.tick(in, cfg);
    flow.onInspectionDone(false, t);
    t += 150; in.nowMs = t;                 // 超过 reverseMinMs=100
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::WaitRemoval && out.motion == 0,
           "入口一直有件时不应无限反转");

    // 14) 同时出现新的 P1 上升沿（后件顶上来）→ 继续送
    in.inletEdges = 11; t += 100; in.nowMs = t;
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Recovering && out.motion == 1,
           "取件期间出现新到达应继续送");

    // 15) 送料超时 → 故障并停电机
    flow.reset(t);
    in.inlet = true; in.station = false; t += 100; in.nowMs = t;
    flow.tick(in, cfg);
    t += 1200; in.nowMs = t;
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Fault && out.alarm && out.motion == 0,
           "送料超时应报故障并停电机");

    // 16) 故障到点自动回空闲
    t += 600; in.nowMs = t;
    flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Idle, "故障超时应自动回空闲");

    // 17) 边界：送出超时但检测位仍被占 → 卡料，必须报警而不是重检同一件
    flow.reset(t);
    in.inlet = true; in.inletEdges = 20; in.station = false; in.stationEdges = 20;
    t += 100; in.nowMs = t;
    flow.tick(in, cfg);
    in.station = true; in.stationEdges = 21; t += 100; in.nowMs = t;
    flow.tick(in, cfg);
    flow.onInspectionDone(true, t);
    t += 1200; in.nowMs = t;                // 超过 ejectTimeoutMs=1000，P2 仍为高
    out = flow.tick(in, cfg);
    expect(flow.state() == InspectionFlow::State::Fault && out.alarm && out.motion == 0,
           "送出超时且检测位仍被占应报卡料故障");

    if (g_flowFail == 0)
    {
        LOG_INFO("自检流程状态机: 17 项断言全部通过");
    }
    return g_flowFail;
}

int SelfTest::checkLineSim()
{
    g_flowFail = 0;

    LineSim& sim = LineSim::instance();

    /*
        件距行程取 1000 ms，感应窗口 = ±40 ms，便于用整数时刻断言。
        时间步长一律 ≤ 200 ms：tick() 对超过 500 ms 的间隔会做"防瞬移"钳位
        （只按一个采样周期推进），跨度太大反而测不出正常几何。
    */
    sim.configure(1000);
    sim.reset();
    sim.setPieceLimit(2);

    sim.tick(100000);                      // 首件上料
    expect(sim.snapshot().onLine == 1, "虚拟线：首件应出现在入口");
    expect(sim.level(1), "虚拟线：入口探头应为有件");
    expect(!sim.level(2), "虚拟线：检测位应为空");

    sim.setMotion(1);
    sim.tick(100200);
    sim.tick(100400);                      // 正转 400 ms
    expect(!sim.level(1), "虚拟线：工件离开入口后入口应为空");
    expect(!sim.level(2), "虚拟线：工件未到检测位时检测位应为空");

    sim.tick(100600);
    sim.tick(100800);
    sim.tick(101000);                      // 正转满一个件距
    expect(sim.level(2), "虚拟线：工件应到达检测位");
    expect(sim.snapshot().produced == 2, "虚拟线：上一件到检测位时应同时上料下一件");
    expect(sim.level(1), "虚拟线：下一件应同时在入口（件距 = 探头间距）");

    sim.setMotion(0);
    sim.tick(101200);
    expect(sim.level(2), "虚拟线：停带期间工件不应移动");

    sim.setMotion(-1);
    sim.tick(101400);                      // 反转 200 ms
    expect(!sim.level(2), "虚拟线：反转后工件应离开检测位");

    sim.reset();
    sim.setMotion(0);

    if (g_flowFail == 0)
    {
        LOG_INFO("自检虚拟产线: 10 项断言全部通过");
    }
    return g_flowFail;
}

int SelfTest::run(HallService& hall, WebRouter& router)
{
    LOG_INFO("---- 自检开始 ----");

    // 0) 自动流程状态机：纯逻辑断言，不依赖任何硬件
    const int flowFailures = checkFlowMachine();
    if (flowFailures != 0)
    {
        LOG_ERROR("自检失败: 流程状态机 %d 项不通过", flowFailures);
        return 5;
    }

    // 0.1) 虚拟产线几何（--stub 的信号来源）
    const int lineFailures = checkLineSim();
    if (lineFailures != 0)
    {
        LOG_ERROR("自检失败: 虚拟产线 %d 项不通过", lineFailures);
        return 6;
    }

    const std::string deviceId =
        ConfigManager::instance().system().getString("selftest.device_id", "cam_front");

    // 1) 上行：构造原始报文 → 解码为业务消息
    nlohmann::json payload;
    payload["deviceId"] = deviceId;
    payload["command"]  = "CAPTURE";

    BusinessMessage message =
        MessageCodec::makeEvent("cmd.device.capture", "selftest", payload);

    std::string raw;
    if (!MessageCodec::encode(message, raw))
    {
        LOG_ERROR("自检失败: 报文编码异常");
        return 2;
    }

    BusinessMessage decoded;
    if (!MessageCodec::decode(raw, decoded))
    {
        LOG_ERROR("自检失败: 报文解码异常");
        return 3;
    }

    // 2) 业务链路：大厅 → 安全 → 场景 / 指令
    if (!hall.handle(decoded))
    {
        LOG_WARN("自检: 业务处理返回失败（无硬件时属预期）");
    }

    // 3) 整件检测流程：投递一次 dryRun 请求（不等真实时长）
    //    dryRun=true 时送料/退料/拍照间隔全部归零，只验证调用链是否连通。
    {
        nlohmann::json inspectPayload;
        inspectPayload["workpieceId"] = "SELFTEST-001";
        inspectPayload["dryRun"]      = true;

        BusinessMessage inspectMsg =
            MessageCodec::makeEvent("cmd.inspect.start", "selftest", inspectPayload);

        if (!hall.handle(inspectMsg))
        {
            LOG_WARN("自检: 检测流程未接受请求（无硬件时可能缺少传输带或相机，属预期）");
        }

        // 检测流程跑在工作线程上，留一小段时间让它把链路走完再退出
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }

    // 4) 下行：模拟一次 HTTP 调用，验证路由与响应序列化
    WebRouter::HttpResponse response =
        router.handle("POST", "/api/device/capture", raw);

    LOG_INFO("自检 WebRouter: code=%d body=%s", response.code, response.body.c_str());

    // 这一步验的是"路由是否通、响应能否序列化"，不是验硬件。
    // 无硬件的回归环境（WSL）相机打不开，设备层会如实返回失败码，
    // 因此不要求 200，只要求响应是带 ok 字段的合法 JSON。
    if (response.code != 200)
    {
        LOG_WARN("自检: 设备拍照返回 code=%d（无硬件环境属预期）", response.code);
    }

    bool wellFormed = false;
    try
    {
        const nlohmann::json body = nlohmann::json::parse(response.body);
        wellFormed = body.is_object() && body.find("ok") != body.end();
    }
    catch (...)
    {
        wellFormed = false;
    }

    if (!wellFormed)
    {
        LOG_ERROR("自检失败: 路由响应不是合法 JSON 或缺少 ok 字段");
        return 4;
    }

    LOG_INFO("---- 自检通过 ----");
    return 0;
}

} // namespace check
