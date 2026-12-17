/*
    check_test —— 工件缺陷检测系统入口

    本文件只做三件事，不承载任何实现细节：
      1) 基础设施就绪：启动参数 → 配置 → 日志（由 App 收敛）
      2) 创建层间缓冲与三层对象，按 数据层 → 业务层 → 表现层 顺序启停
      3) 进入运行态（正常模式阻塞；--selftest 跑通全链路后退出）

    依赖方向：表现层 → 业务层 → 数据层，单向不可逆。
    各层内部的协议解析、DAO 装载、设备装配、路由绑定等细节，
    全部封装在对应层的 init() / start() 中，入口不感知。
*/

#include "business_layer/business_layer.h"
#include "common/app/app.h"
#include "common/buffer/buffer.h"
#include "common/stub_mode.h"
#include "data_layer/data_layer.h"
#include "presentation_layer/presentation_layer.h"

int main(int argc, char** argv)
{
    using namespace check;

    // 全桩模式必须在任何层初始化之前定下来：设备工厂据此决定产出桩产品
    const Options options = Options::parse(argc, argv);
    StubMode::setEnabled(options.stub);

    // 只读预检：不初始化任何层，检查环境后立即返回
    if (options.preflight)
    {
        return App::preflight(argc, argv);
    }

    if (!App::init(argc, argv))
    {
        return 1;
    }

    // 层间缓冲：入口统一创建，数据层写入，业务层经设备管理器读取
    FrameBuffer      frameBuffer;
    DeviceDataBuffer dataBuffer;

    // 三层对象：依赖自下而上注入
    DataLayer         dataLayer(frameBuffer, dataBuffer);
    BusinessLayer     businessLayer(dataLayer.devices());
    PresentationLayer presentationLayer(businessLayer.hall());

    if (!dataLayer.init() || !businessLayer.init() || !presentationLayer.init())
    {
        App::shutdown();
        return 1;
    }

    const bool started = dataLayer.start()
                      && businessLayer.start()
                      && presentationLayer.start();

    int rc = 1;
    if (started)
    {
        if (App::options().inspect)
        {
            // 现场验证（--inspect）：跑一次真实检测后退出，不进入常驻事件循环
            rc = businessLayer.inspectOnce(false) ? 0 : 1;
        }
        else if (App::options().flowTest)
        {
            // 无硬件联调（--flow-test）：仿真产线驱动整条自动流程后退出
            rc = businessLayer.flowTest(90) ? 0 : 1;
        }
        else
        {
            rc = presentationLayer.run();
        }
    }

    // 逆序停止：表现层 → 业务层 → 数据层
    presentationLayer.stop();
    businessLayer.stop();
    dataLayer.stop();
    App::shutdown();

    return rc;
}
