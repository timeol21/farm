#include "business_layer/business_layer.h"

#include "common/config/config_manager.h"
#include "common/contract/business_message.h"
#include "common/log/logger.h"
#include "common/paths/paths.h"
#include "data_layer/device/device_manager.h"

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
    // 各业务服务的初始化动作在此统一编排；当前服务均为无状态构造，暂无需额外动作。
    LOG_INFO("业务层就绪：大厅 / 安全 / 设备 / 指令 / AI / 检测流程");
    return true;
}

bool BusinessLayer::start()
{
    if (started_)
    {
        return true;
    }

    // 检测流程服务先行启动：它会拉起工作线程，接收大厅投递的检测请求
    inspection_.start();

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

    // 逆序停止：先停定时任务（不再产生触发），再停检测流程（会让传送带停下）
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
