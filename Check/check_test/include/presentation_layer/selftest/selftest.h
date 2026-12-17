#ifndef CHECK_PRESENTATION_SELFTEST_H
#define CHECK_PRESENTATION_SELFTEST_H

namespace check
{

class HallService;
class WebRouter;

/*
    表现层 · 全链路自检
    职责：构造一条模拟报文，走完
          codec → router → hall → security → scene/command → 数据层
          以验证各层装配是否正确、消息能否贯通。
    约束：不改动任何运行时状态；无硬件时下行为失败属预期，仅记录告警。
    位置说明：自检需要同时触达最上层的 router 与业务出口 hall，
              因此归属表现层，避免 common 反向依赖上层。
*/
class SelfTest
{
public:
    // 返回 0 表示链路贯通；非 0 为失败码
    static int run(HallService& hall, WebRouter& router);

    // 自动流程状态机的离线断言（纯逻辑，不依赖任何硬件）；返回失败项数
    static int checkFlowMachine();

    // 虚拟产线几何的离线断言（--stub 用，纯逻辑）；返回失败项数
    static int checkLineSim();
};

} // namespace check

#endif // CHECK_PRESENTATION_SELFTEST_H
