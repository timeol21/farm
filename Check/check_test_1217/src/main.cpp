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
#include "data_layer/data_layer.h"
#include "presentation_layer/presentation_layer.h"

int main(int argc, char** argv)
{
    using namespace check;

    // 只读预检：不初始化任何层，检查环境后立即返回
    if (Options::parse(argc, argv).preflight)
    {
        return App::preflight(argc, argv);
    }

    // 登记推理库基线：写 third_party/runtime/rknnrt_baseline.md5 后立即返回
    if (Options::parse(argc, argv).recordRknnLib)
    {
        return App::recordRknnLib(argc, argv);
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

    const Options opts = Options::parse(argc, argv);

    /*
        仅图片批量识别（--capture_old）：
        只加载配置并调用 AI 识别 photo/raw 下用户放入的图片；
        不初始化数据层/表现层、不装载相机设备、不启动定时清理，
        因此不会打开相机、不会创建或清理
        photo/{raw,result,result_defect,archive}/<相机>/<YYYYMMDD_HH> 目录，
        避免自动生成的空小时目录或清理逻辑动到用户按机位放好的图片。
    */
    if (opts.captureOld)
    {
        if (!businessLayer.init())
        {
            App::shutdown();
            return 1;
        }
        const int batchRc = businessLayer.captureOld() ? 0 : 1;
        businessLayer.stop();
        App::shutdown();
        return batchRc;
    }

    if (!dataLayer.init() || !businessLayer.init() || !presentationLayer.init())
    {
        App::shutdown();
        return 1;
    }

    const bool started = dataLayer.start()
                      && businessLayer.start()
                      && presentationLayer.start();

    int rc = 1;
    if (!started)
    {
        rc = 1;
    }
    else if (Options::parse(argc, argv).capture)
    {
        // 单次拍照识别：拍一张、跑一次推理、结果落盘，然后退出
        rc = businessLayer.captureOnce(std::string()) ? 0 : 1;
    }
    else
    {
        rc = presentationLayer.run();
    }

    // 逆序停止：表现层 → 业务层 → 数据层
    presentationLayer.stop();
    businessLayer.stop();
    dataLayer.stop();
    App::shutdown();

    return rc;
}
