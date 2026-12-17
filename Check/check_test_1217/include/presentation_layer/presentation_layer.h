#ifndef CHECK_PRESENTATION_LAYER_H
#define CHECK_PRESENTATION_LAYER_H

#include "business_layer/hall_service.h"
#include "presentation_layer/protocol/northbound/mqtt_service.h"
#include "presentation_layer/protocol/northbound/tcp_service.h"
#include "presentation_layer/protocol/northbound/web_server.h"
#include "presentation_layer/router/web_router.h"

namespace check
{

/*
    表现层 · 层聚合入口
    职责：对外只暴露 init / start / run / stop。
          内部装配全部对外交互通道：
            protocol/northbound  —— 上位机协议解析（Web / MQTT / TCP）
            codec                —— 原始报文 ↔ 统一业务消息
            router               —— 请求 → 业务消息的路由适配
            qt                   —— 本地 Qt 页面（后续接入，与协议通道并列）
    约束：只依赖 common 与业务层；不引用数据层任何类型。
    main 只需要 presentation.start()，无需知道内部有哪些通道。
*/
class PresentationLayer
{
public:
    explicit PresentationLayer(HallService& hall);
    ~PresentationLayer();

    PresentationLayer(const PresentationLayer&) = delete;
    PresentationLayer& operator=(const PresentationLayer&) = delete;

    bool init();
    bool start();
    void stop();

    // 进入运行态：自检模式跑一遍全链路后返回；否则阻塞至退出信号
    int run();

private:
    HallService& hall_;

    WebServer    webServer_;
    MqttService  mqtt_;
    TcpService   tcp_;
    WebRouter    router_;

    // 通道开关：来自 protocols.json，决定 start/stop 是否触达该通道
    bool webEnabled_ = true;
    bool mqttEnabled_ = true;
    bool tcpEnabled_ = false;
    unsigned short tcpPort_ = 9000;

    bool started_ = false;
};

} // namespace check

#endif // CHECK_PRESENTATION_LAYER_H
