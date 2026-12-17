#include "business_layer/business_layer.h"

#include <chrono>
#include <thread>

#include "business_layer/flow_plant.h"
#include "common/app/app.h"
#include "common/config/config_manager.h"
#include "common/contract/business_message.h"
#include "common/log/logger.h"
#include "common/paths/paths.h"
#include "data_layer/device/device_manager.h"
#include "data_layer/device/line_sim.h"

namespace check
{

BusinessLayer::BusinessLayer(DeviceManager& devices)
    : devices_(devices)
    , security_()
    , ai_()
    , device_(devices, ai_)
    , command_(devices)
    , inspection_(devices, ai_)
    , hall_(security_, device_, command_, inspection_)
{
}

BusinessLayer::~BusinessLayer()
{
    stop();
}

bool BusinessLayer::init()
{
    /*
        全桩模式（--stub）：相机 / PLC / 探头全部由工厂换成桩产品，
        AI 不推理直接按合格返回。这里只做两件编排层的事：
          1) 给虚拟产线设定上料上限（0 = 不限，连续生产）；
          2) 设定"每 N 件注入一件 NG"，把退回分支也覆盖到（0 = 全部合格）。
        与 --flow-test 互斥：全桩模式用的是真实设备接口，不需要 FlowPlant。
    */
    if (App::options().stub)
    {
        const Config& system = ConfigManager::instance().system();
        const int ngEvery = system.getInt("stub.ng_every", 2);
        const int pieces  = system.getInt("stub.pieces", 0);

        LineSim::instance().configure(3000);       // 传输带启动后会按配置覆盖
        LineSim::instance().setPieceLimit(pieces);

        inspection_.setSimNgEvery(ngEvery);

        LOG_INFO("[桩] 全桩模式已启用：无相机 / 无 PLC / 无传感器 / 无电机驱动");
        LOG_INFO("[桩] 判定注入：每 %d 件判一次 NG（0 = 全部合格）；"
                 "上料上限 %d 件（0 = 不限）", ngEvery, pieces);
    }

    // 无硬件联调：把流程信号与电机动作换成仿真产线。
    // 必须在 inspection_.start() 之前注入，否则流程线程会先按真实探头初始化。
    if (App::options().flowTest && !App::options().stub)
    {
        plant_.reset(new FlowPlant());
        plant_->setTargetPieces(
            ConfigManager::instance().system().getInt("flow.test_pieces", 4));

        inspection_.setFlowDryRun(true);
        inspection_.setSimNgEvery(
            ConfigManager::instance().system().getInt("flow.test_ng_every", 2));
        inspection_.setFlowDeps(plant_->deps());

        LOG_INFO("[仿真] 已启用仿真产线联调模式（不驱动真实电机，不依赖 PLC）");
    }

    LOG_INFO("业务层就绪：大厅 / 安全 / 设备 / 指令 / AI / 检测流程");
    return true;
}

bool BusinessLayer::start()
{
    if (started_)
    {
        return true;
    }

    // 检测流程服务先行启动：它会拉起流程线程（或工作线程）
    inspection_.start();

    // 仿真产线随业务层一起起，晚于流程线程，保证 deps 已注入
    if (plant_)
    {
        plant_->start();
    }

    registerPeriodicTasks();
    timer_.start();
    started_ = true;
    return true;
}

void BusinessLayer::stop()
{
    if (!started_)
    {
        return;
    }

    // 逆序停止：先停仿真产线（不再产生信号），再停定时任务，最后停检测流程
    if (plant_)
    {
        plant_->stop();
    }
    timer_.stop();
    inspection_.stop();
    started_ = false;
    LOG_INFO("业务层已停止");
}

bool BusinessLayer::inspectOnce(bool dryRun)
{
    if (!started_)
    {
        LOG_ERROR("业务层未启动，无法执行检测");
        return false;
    }

    InspectionService::Request request;
    request.trigger = "cli";
    request.dryRun  = dryRun;

    LOG_INFO("现场验证：开始一次完整检测（dryRun=%d）", (int)dryRun);
    return inspection_.runSync(request);
}

bool BusinessLayer::flowTest(int maxSeconds)
{
    if (!started_ || !plant_)
    {
        LOG_ERROR("仿真产线未启用，无法执行 --flow-test（检查 flow.enabled 配置）");
        return false;
    }

    LOG_INFO("[仿真] 开始联调：目标 %d 件，最多等待 %d 秒", plant_->produced(), maxSeconds);

    const int steps = maxSeconds * 10;   // 每 100 ms 检查一次
    for (int i = 0; i < steps; ++i)
    {
        if (plant_->done())
        {
            break;
        }
        if (i % 50 == 0)
        {
            LOG_INFO("[仿真] 进度：上料 %d / 进箱 %d / 拿走 %d / 当前状态=%s",
                     plant_->produced(), plant_->intoBox(), plant_->takenAway(),
                     InspectionFlow::name(inspection_.flowState()));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    const bool finished = plant_->done();
    LOG_INFO("[仿真] 联调结束：%s（上料 %d / 进箱 %d / 拿走 %d）",
             finished ? "完成" : "超时", plant_->produced(),
             plant_->intoBox(), plant_->takenAway());
    return finished;
}

std::vector<std::string> BusinessLayer::cameraSubdirs() const
{
    std::vector<std::string> out;

    const std::vector<DeviceId> ids = devices_.ids();
    for (size_t i = 0; i < ids.size(); ++i)
    {
        DeviceBase* dev = devices_.get(ids[i]);
        if (dev == nullptr)
        {
            continue;
        }
        if (dev->type() != DeviceType::SERIAL_CAMERA)
        {
            continue;
        }
        const std::string sub = dev->config().image.subdir;
        if (!sub.empty())
        {
            out.push_back(sub);
        }
    }
    return out;
}

void BusinessLayer::registerPeriodicTasks()
{
    const Config& system = ConfigManager::instance().system();

    // ---- 心跳 ----
    const unsigned heartbeatMs = (unsigned)system.getInt("timer.heartbeat_ms", 5000);

    timer_.addPeriodic("heartbeat", heartbeatMs, [this]() {
        BusinessMessage event;
        event.type       = "event.heartbeat";
        event.source     = "timer";
        event.payload["deviceCount"] = devices_.count();
        event.payload["processed"]   = hall_.processedCount();

        hall_.handle(event);
    });

    // ---- 存储清理：按小时分区，超期整目录删除 ----
    const int          retentionHours = system.getInt("storage.retention_hours", 24);
    const unsigned     cleanupMs      = (unsigned)system.getInt("storage.cleanup_interval_ms", 600000);
    const bool         cleanupOnStart = system.getBool("storage.cleanup_on_start", true);
    const std::string  rawDir         = system.getString("storage.raw_dir", "photo/raw");
    const std::string  resultDir      = system.getString("storage.result_dir", "photo/result");
    const std::string  archiveDir     = system.getString("storage.archive_dir", "photo/archive");
    const std::string  txtDir =
        ConfigManager::instance().ai().getString("io.result_txt_dir", "photo/result_txt");

    const std::vector<std::string> cameras = cameraSubdirs();

    LOG_INFO("存储策略：保留 %d 小时，分区=小时，清理周期=%u ms，相机目录 %u 个",
             retentionHours, cleanupMs, (unsigned)cameras.size());

    timer_.addPeriodic("storage.cleanup", cleanupMs, [rawDir, resultDir, archiveDir, txtDir,
                                                      retentionHours, cameras]() {
        int removed = 0;
        removed += Paths::purgeExpired(rawDir, retentionHours, cameras);
        removed += Paths::purgeExpired(resultDir, retentionHours, cameras);
        removed += Paths::purgeExpired(txtDir, retentionHours, cameras);
        removed += Paths::purgeExpired(archiveDir, retentionHours, cameras);

        if (removed > 0)
        {
            LOG_INFO("存储清理：删除过期小时分区 %d 个", removed);
        }
    }, cleanupOnStart);
}

} // namespace check
