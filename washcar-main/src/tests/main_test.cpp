// =============================================================================
// 【注意】这个文件在 src/tests/ 下, 但它不是测试 —— 它是整个程序的入口。
//   编译归属: src/CMakeLists.txt 的 add_executable(main ${SRC_FILES}),
//             只有 main 目标编它; 各 *_test.cpp 各有自己的 main, 互不影响。
//   历史: 原名 src/text/main_test.cpp(目录名是 tests 的拼写错误),
//         2026-11-02 一度改为 src/app/app_main.cpp, 2026-11-03 按现场习惯改回本名。
//
// 阅读顺序: 装配期用到的函数与类型声明 → main(逐层装配 / 启动 / 关停) → 实现。
//
// 分层与构造顺序不是一回事:
//   依赖方向恒为 表示层 → 业务层 → 数据层, 但构造顺序必须是"被依赖者先建",
//   所以下面的装配是 公共层 → 数据层 → 业务层 → 表示层 → 传输。
//   传输(MQTT/HTTP)的实现放在 business_layer/command 下, 属于业务层, 只是要拿
//   表示层的 handler, 才排在控制器之后 —— 这正是"分层管依赖, 不管先后"。
// =============================================================================
#include "common/config/config_manager.h"
#include "common/log/log_manager.h"
#include "common/log/log_system.h"
#include "common/sqlite/database_manager.h"

#include "data_layer/ai/ai_dao.h"
#include "data_layer/camera/camera.h"
#include "data_layer/camera/camera_device.h"
#include "data_layer/camera/camera_instance_set.h"
#include "data_layer/camera/frame_store.h"
#include "data_layer/command/command_dao.h"
#include "data_layer/fx_plc/fx_plc_instance_set.h"
#include "data_layer/gpio_device/door_lock.h"
#include "data_layer/gpio_device/gpio_device_instance_set.h"
#include "data_layer/sensor/temp_humid_sensor.h"
#include "data_layer/serial_direct_device/serial_direct_device_instance_set.h"

#include "business_layer/command/command_service.h"
#include "business_layer/command/http/http_server.h"
#include "business_layer/command/mqtt/message_buffer.h"
#include "business_layer/command/mqtt/mqtt_service.h"
#include "business_layer/command/mqtt/protocol.h"
#include "business_layer/detection/detection.h"
#include "business_layer/detection/detection_result_cache.h"
#include "business_layer/device/device_acquisition_task.h"
#include "business_layer/device/device_manage_service.h"
#include "business_layer/device/device_service.h"
#include "business_layer/device/device_status_cache.h"
#include "business_layer/lobby/lobby_service.h"
#include "business_layer/safety/auth_service.h"
#include "business_layer/safety/safety_service.h"
#include "business_layer/timer.h"
#include "business_layer/washcar/washcar_service.h"

#include "presentation_layer/admin_controller.h"
#include "presentation_layer/composite_controller.h"
#include "presentation_layer/http_controller.h"
#include "presentation_layer/mqtt_controller.h"

#include <chrono>
#include <csignal>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

// ---- 进程信号 ----
// 信号处理器只能碰无锁对象, 所以它只写这个标志; 提示和轮询在下面的函数里做
volatile std::sig_atomic_t g_terminationSignum = 0;

void onTerminationSignal(int signum);
void installTerminationHandlers();
int waitForTerminationSignal();
std::string terminationReason(int signum);

// ---- 装配辅助 ----
// 装配期失败统一走异常: main 只捕获一次, 不必每步 if + return
[[noreturn]] void fail(const std::string& message);

// 存储引导的产物: 一个 sqlite 连接下的两个 DAO。
// DAO 带 mutex / 连接绑定, 不可移动; 按值返回靠 C++17 的拷贝消除, 不会真的搬对象。
struct StorageDaos {
    CommandDao command;
    ModuleDao module;

    explicit StorageDaos(DatabaseManager& database)
        : command(database.getCommandDB()), module(database) {}
};

// 库 + DAO + MQTT 离线消息落库, 三件事共用一个连接, 所以一起引导
StorageDaos initializeStorage(const ConfigManager& config);

// 帧缓冲必须在相机进实例集之前注入, 原因见实现
CameraInstanceSet buildCameraSet(const ConfigManager& config, FrameStore& frameStore);

// 就绪横幅: 启动成功后一次性打完, main 里不再散着拼字符串
void printReady(const ConfigManager& config, const MqttService& mqtt);

}  // namespace

int main(int argc, char* argv[]) {
    installTerminationHandlers();
    try {
        std::cout << "=============================================" << std::endl;
        std::cout << "洗车机集成测试启动" << std::endl;
        std::cout << "=============================================" << std::endl;

        // ============ 公共层: 配置 / 日志 ============
        // 全项目只有这里向 ConfigManager 取业务配置切片, 服务只收自己那张卡
        ConfigManager& config = ConfigManager::instance();
        std::string configError;
        if (!config.loadNearExecutable(argc > 0 ? argv[0] : nullptr, configError)) {
            fail(">>> 致命: 配置加载失败: " + configError);
        }
        config.ensureDataDirs();
        // 必须先打这一行再起日志线程, 否则会和 ConsoleSink 的输出抢同一行
        std::cout << ">>> 日志级别: " << config.logLevel() << std::endl;
        LogSystem::install(config);

        // ============ 数据层 ============
        // 数据层只回答"设备怎么说、东西存在哪": 实例集 / 帧缓冲 / DAO, 不含业务判断
        std::cout << "\n>>> 初始化数据层..." << std::endl;
        StorageDaos storage = initializeStorage(config);

        // 帧缓冲: 相机拉流线程写, 检测服务读
        FrameStore frameStore;

        // 设备实例集: 采哪些 PLC、连哪些相机, 全部由配置生成
        FxPlcInstanceSet plcSet = createPlcSet(config.root());
        CameraInstanceSet cameraSet = buildCameraSet(config, frameStore);

        // ============ 业务层 ============
        // 业务层只认接口与点位表: 采哪些点、什么算故障, 全由 config.machine() 决定
        std::cout << "\n>>> 初始化业务层..." << std::endl;

        // 设备: 数据层实例集注入设备管理器 → 采集任务 → 设备服务(业务侧只拿 IDeviceService)
        std::vector<DoorLock> doorLocks;                // 本机型未接门锁
        std::vector<TempHumidSensor> tempHumidSensors;  // 也未接温湿度
        DeviceManageService deviceManage(std::move(plcSet), std::move(cameraSet),
                                         GPIODeviceInstanceSet(doorLocks),
                                         SerialDirectDeviceInstanceSet(tempHumidSensors));
        DeviceAcquisitionTask acquisition(deviceManage.getFxPlcSet(), config.machine());
        DeviceStatusCache statusCache;
        DeviceService device(deviceManage, statusCache, acquisition, frameStore,
                             config.deviceSettings());
        // 采集起来之前给 PLC / 相机上电留时间, 现场经验值
        std::this_thread::sleep_for(std::chrono::seconds(2));

        // 命令: 云端与本地 HTTP 的下行命令都进这里, 上行通道稍后注入
        CommandService command(storage.command, config.commandSettings());

        // AI 检测: 区域/模型/频率全部来自配置, 空配置 = 不接 AI(模型在构造内加载)
        DetectionResultCache resultCache;
        DetectionService detection(storage.module, frameStore, resultCache,
                                   config.detectionSettings());

        // 安全 / 鉴权 / 定时器 / 洗车: 机型差异收在工厂里, 这里只拿 IWashCarService
        SafetyService safety;
        AuthService auth(config.authSettings());
        Timer timer;
        auto washcar = createWashCarService(device, timer, config.washCarSettings());

        // 大厅: 顶层协调器, 上面这些服务的启停与编排都归它
        LobbyService lobby(config.lobbySettings(), safety, command, device, *washcar, timer,
                           detection);

        // ============ 表示层 ============
        // 表示层只做协议适配: 不判业务规则、不碰设备、不读配置
        std::cout << "\n>>> 初始化表示层..." << std::endl;
        MQTTController mqttController(command, lobby);
        HTTPController httpController(lobby, command, config.httpSettings());
        AdminController adminController(lobby, device, auth, config.logDir());
        CompositeController api(httpController, adminController);

        // ============ 传输: 业务层的对外通道 ============
        // 实现在 business_layer/command, 依赖方向是 表示层 → 业务层;
        // 但要拿表示层的 handler, 所以构造排在控制器之后
        std::cout << "\n>>> 初始化通信..." << std::endl;
        MqttProtocol protocol;
        MqttService mqtt(config.mqttSettings(), mqttController, protocol);
        std::cout << mqtt.describe() << std::endl;
        command.attachMqtt(mqtt);

        const std::string webRoot = (config.executableDir() / "web" / "admin").string();
        std::cout << "  - HTTP: " << config.http().bind << ":" << config.http().port
                  << ", admin=" << webRoot << std::endl;
        HttpServer http(config.http().bind, config.http().port, api, webRoot);

        // ============ 启动 / 运行 / 关停 ============
        // 唯一会抛的 http 放最前: 它失败时后面一个都没起, 不存在半启动要回滚
        http.startOrThrow();
        mqtt.startAsync();
        detection.startDetection();
        lobby.start();

        config.markGoodIfHealthy();   // 起来了才把这份配置记为 lastgood
        printReady(config, mqtt);

        const int signum = waitForTerminationSignal();
        std::cout << terminationReason(signum) << std::endl;
        

        // 与启动反序, 且定时器必须先停: 回调会经命令服务打到下面的传输
        lobby.stop();
        detection.stopDetection();
        mqtt.stopAndWait();
        http.stop();
        std::cout << ">>> 系统已关闭" << std::endl;
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << std::endl;
        return -1;
    }
}

namespace {

void onTerminationSignal(int signum) {
    g_terminationSignum = signum;
}

void installTerminationHandlers() {
    std::signal(SIGINT, onTerminationSignal);
    std::signal(SIGTERM, onTerminationSignal);
}

int waitForTerminationSignal() {
    // 200ms 粒度: 收到信号后, 提示与真正开始关停之间的延迟肉眼看不出
    while (g_terminationSignum == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    return static_cast<int>(g_terminationSignum);
}

std::string terminationReason(int signum) {
    if (signum == SIGINT) {
        return "\n>>> 接收到 Ctrl+C，正在关闭系统...";
    }
    return "\n>>> 接收到终止信号，正在关闭系统...";
}

[[noreturn]] void fail(const std::string& message) {
    throw std::runtime_error(message);
}

StorageDaos initializeStorage(const ConfigManager& config) {
    auto& database = DatabaseManager::instance();
    if (!database.init(config.storageDir())) {
        fail(">>> 错误：数据库初始化失败, path=" + config.storageDir());
    }

    // MQTT outbox 必须接真实库: 不注入时 saveToDatabase 直接 return, 断网期间的上报会被静默丢弃
    MessageBuffer& outbox = MessageBuffer::getInstance();
    outbox.setDatabase(database.getCommandDB());
    outbox.setLogger([](const std::string& msg) { LOG_INFO("[MessageBuffer] " + msg); });
    // 启动自检: 没接上库就不许起, 否则问题会推迟到断网时才暴露
    if (!outbox.hasDatabase()) {
        fail(">>> 致命: MQTT outbox 未接数据库,离线消息会丢失,拒绝启动");
    }

    return StorageDaos(database);
}

CameraInstanceSet buildCameraSet(const ConfigManager& config, FrameStore& frameStore) {
    std::unordered_map<std::string, std::unique_ptr<Camera>> cameras;
    for (const auto& cam : config.cameras()) {
        std::cout << "  - camera[" << cam.id << "]: " << cam.url << std::endl;
        CameraDevice cameraDev(cam.id, cam.name, cam.url);
        auto camera = std::make_unique<Camera>(cameraDev);
        // 拉流线程只往 frameStore 写帧, 这里不注入的话帧缓冲永远是空的
        camera->setFrameCache(&frameStore);
        cameras.emplace(cam.id, std::move(camera));
    }
    return CameraInstanceSet(std::move(cameras));
}

void printReady(const ConfigManager& config, const MqttService& mqtt) {
    std::cout << "\n>>> 系统启动完成!" << std::endl;
    mqtt.printReadyLine();
    std::cout << "  - HTTP 服务: http://" << config.http().bind << ":" << config.http().port
              << std::endl;
    std::cout << "  - 盒号: " << config.box().boxNo << std::endl;
    std::cout << "\n按 Ctrl+C 停止系统" << std::endl;
    std::cout << "=============================================" << std::endl;
}

}  // namespace
