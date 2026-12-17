/*
    check_cam_1125 —— 数据集采集专用：跑一次，拍一张

    【这是什么】
      从 check_test.old.1125 里原样抽出的"相机"这一条链路，只做一件事：
      触发一次拍照、把 JPEG 落到 photo/raw/ 下、打印路径，然后退出。

    【保留了什么】
      SerialCameraDevice    CDC 私有协议（拍/读长度/整图读）、OSD 时间水印、握手、重试
      DeviceSpecBuilder     devices.json 解析，参数与 1125 完全一致
      ConfigManager/Paths/Logger  四份配置、项目根推导、日志
    以上全部是从 1125 直接复制，未做任何修改；后续 1125 的相机改动可整体覆盖过来。

    【去掉了什么】
      AI 推理、业务流程、Web/MQTT/TCP、PLC、探头、传输带、灯控、保护机制。
      所以本程序不会推理、不会判定、不会清理旧图 —— 拍的图会一直留着当数据集。

    【用法】
      ./build/check_cam_1125                       # 用默认 config/
      ./build/check_cam_1125 --config-dir /path    # 换配置目录
      ./build/check_cam_1125 --log-dir /path       # 换日志目录

      对 devices.json 里每台 enabled 的 SERIAL_CAMERA 各拍一张，然后退出。
      当前配置只有 cam_front，所以跑一次 = 一张。
      照片路径会单独打到 stdout（不带时间戳前缀），方便脚本直接取。

    【相机行为】
      - 首次插上要等约 10 秒固件才就绪，程序会自动握手等待（最多 15 秒）
      - 每张照片都重新下发 OSD 时间水印，图上时间与文件名时间同源
      - 拍照失败会按 devices.json 的 camera.retry 自动重试
*/
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "common/buffer/buffer.h"
#include "common/config/config_manager.h"
#include "common/config/options.h"
#include "common/log/logger.h"
#include "common/paths/paths.h"
#include "data_layer/device/network_gateway_service.h"
#include "data_layer/device/serial_camera_device.h"

int main(int argc, char** argv)
{
    using namespace check;

    const Options opt = Options::parse(argc, argv);

    // ---- 项目根：默认由可执行文件位置推导（<root>/build/check_cam_1125 → <root>）----
    if (!Paths::init(opt.rootDir))
    {
        ::fprintf(stderr, "项目根目录推导失败，请用 --root 指定\n");
        return 2;
    }

    const std::string configDir =
        opt.configDir.empty() ? Paths::resolve("config") : Paths::resolve(opt.configDir);

    if (!ConfigManager::instance().load(configDir))
    {
        ::fprintf(stderr, "配置加载失败：%s\n", configDir.c_str());
        return 2;
    }

    const Config&     sys    = ConfigManager::instance().system();
    const std::string level  = sys.getString("log.level", "info");
    const std::string logDir = Paths::resolve(
        opt.logDir.empty() ? sys.getString("log.dir", "log") : opt.logDir);

    Logger& logger = Logger::instance();
    logger.init(level, logDir);

    LOG_INFO("============================================================");
    LOG_INFO("  check_cam_1125  数据集采集（运行一次拍一张）");
    LOG_INFO("  项目根: %s", Paths::root().c_str());
    LOG_INFO("  配置目录: %s", configDir.c_str());
    LOG_INFO("  日志目录: %s", logDir.c_str());
    LOG_INFO("============================================================");

    // 相机只需要这三样基础设施：帧缓冲、设备数据缓冲、网关会话（用于设备状态上报）
    FrameBuffer           frameBuffer;
    DeviceDataBuffer      dataBuffer;
    NetworkGatewayService gateway;
    gateway.start();

    int  shot   = 0;
    int  failed = 0;
    bool first  = true;

    for (const DeviceSpec& spec : ConfigManager::instance().devices())
    {
        if (spec.type != DeviceType::SERIAL_CAMERA || !spec.enabled)
        {
            continue;
        }

        // 多机位时串行拍，按配置间隔错开，避免抢同一路 USB 带宽
        if (!first)
        {
            const int gap =
                spec.camera.interCameraGapMs > 0 ? spec.camera.interCameraGapMs : 1500;
            std::this_thread::sleep_for(std::chrono::milliseconds(gap));
        }
        first = false;

        LOG_INFO("[拍照] 相机 %s（%s）", spec.id.c_str(), spec.serial.device.c_str());

        SerialCameraDevice camera(spec, gateway, frameBuffer, dataBuffer);

        if (!camera.start())
        {
            LOG_ERROR("[拍照] 相机 %s 启动失败，跳过", spec.id.c_str());
            ++failed;
            continue;
        }

        const bool ok = camera.writeCommand("CAPTURE");
        const std::string path = camera.lastImagePath();
        camera.stop();

        if (!ok)
        {
            LOG_ERROR("[拍照] 相机 %s 拍照失败", spec.id.c_str());
            ++failed;
            continue;
        }

        ++shot;
        LOG_INFO("[拍照] 相机 %s 完成：%s", spec.id.c_str(), path.c_str());

        // 单独一行纯路径，方便脚本/管道直接取
        ::printf("%s\n", path.c_str());
    }

    gateway.stop();

    if (shot == 0)
    {
        if (failed == 0)
        {
            ::printf("没有启用的串口相机，检查 config/devices.json 里的 enabled\n");
        }
        else
        {
            ::printf("拍摄失败（%d 台），详见日志\n", failed);
        }
    }
    ::printf("本次拍摄 %d 张，失败 %d 台\n", shot, failed);

    logger.shutdown();
    return (failed == 0 && shot > 0) ? 0 : 1;
}
