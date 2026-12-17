#include "presentation_layer/presentation_layer.h"

#include "common/app/app.h"
#include "common/config/config_manager.h"
#include "common/log/logger.h"
#include "presentation_layer/selftest/selftest.h"

namespace check
{

PresentationLayer::PresentationLayer(HallService& hall)
    : hall_(hall)
    , webServer_((unsigned short)ConfigManager::instance().protocols().getInt("web.port", 8080))
    , mqtt_()
    , tcp_((unsigned short)ConfigManager::instance().protocols().getInt("tcp.port", 9000))
    , router_(hall)
{
    const Config& protocols = ConfigManager::instance().protocols();
    webEnabled_  = protocols.getBool("web.enabled", true);
    mqttEnabled_ = protocols.getBool("mqtt.enabled", true);
    tcpEnabled_  = protocols.getBool("tcp.enabled", false);
    tcpPort_     = (unsigned short)protocols.getInt("tcp.port", 9000);
}

PresentationLayer::~PresentationLayer()
{
    stop();
}

bool PresentationLayer::init()
{
    // 协议通道与路由的绑定属于表现层内部细节，main 不感知。
    webServer_.setRequestHandler(&WebRouter::bridge, &router_);

    LOG_INFO("表现层就绪：web:%s(%u) mqtt:%s tcp:%s(%u) qt(预留)",
             webEnabled_ ? "on" : "off", (unsigned)webServer_.port(),
             mqttEnabled_ ? "on" : "off",
             tcpEnabled_ ? "on" : "off", (unsigned)tcpPort_);
    return true;
}

bool PresentationLayer::start()
{
    if (started_)
    {
        return true;
    }

    const Config& protocols = ConfigManager::instance().protocols();

    if (webEnabled_)
    {
        webServer_.start();
    }
    if (mqttEnabled_)
    {
        mqtt_.connect(protocols.getString("mqtt.broker", "127.0.0.1"),
                      protocols.getInt("mqtt.port", 1883),
                      protocols.getString("mqtt.client_id", "check_test"));
    }
    if (tcpEnabled_)
    {
        tcp_.start();
    }

    started_ = true;
    LOG_INFO("表现层已启动");
    return true;
}

void PresentationLayer::stop()
{
    if (!started_)
    {
        return;
    }

    if (tcpEnabled_)
    {
        tcp_.stop();
    }
    if (mqttEnabled_)
    {
        mqtt_.disconnect();
    }
    if (webEnabled_)
    {
        webServer_.stop();
    }

    started_ = false;
    LOG_INFO("表现层已停止");
}

int PresentationLayer::run()
{
    if (App::options().selfTest)
    {
        return SelfTest::run(hall_, router_);
    }

    App::waitForExit();
    return 0;
}

} // namespace check
