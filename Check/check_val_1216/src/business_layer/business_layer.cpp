#include "business_layer/business_layer.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <chrono>

#include "common/config/config_manager.h"
#include "common/contract/business_message.h"
#include "common/log/logger.h"
#include "common/paths/paths.h"
#include "data_layer/device/device_manager.h"

namespace check
{

namespace
{

std::string toLowerAscii(const std::string& s)
{
    std::string out(s);
    for (size_t i = 0; i < out.size(); ++i)
    {
        out[i] = (char)std::tolower((unsigned char)out[i]);
    }
    return out;
}

std::string fileExtension(const std::string& name)
{
    const std::string::size_type dot = name.find_last_of('.');
    if (dot == std::string::npos)
    {
        return std::string();
    }
    return toLowerAscii(name.substr(dot));
}

std::string baseNameOf(const std::string& path)
{
    const std::string::size_type slash = path.find_last_of('/');
    return (slash == std::string::npos) ? path : path.substr(slash + 1);
}

bool isImageFile(const std::string& name)
{
    const std::string ext = fileExtension(name);
    return ext == ".jpg" || ext == ".jpeg" || ext == ".png" || ext == ".bmp";
}

/*
    递归收集图片。深度上限 6 层，防符号链接环；子目录先排序再递归，
    配合调用方的整体排序，保证处理顺序稳定（文件名带时间戳 = 时间顺序）。
*/
void collectImages(const std::string& dir, std::vector<std::string>& out, int depth)
{
    if (depth > 6)
    {
        return;
    }

    DIR* dp = ::opendir(dir.c_str());
    if (dp == nullptr)
    {
        return;
    }

    std::vector<std::string> subdirs;
    struct dirent* ent = nullptr;
    while ((ent = ::readdir(dp)) != nullptr)
    {
        const std::string name = ent->d_name;
        if (name == "." || name == "..")
        {
            continue;
        }

        const std::string full = dir + "/" + name;
        struct stat     st;
        if (::stat(full.c_str(), &st) != 0)
        {
            continue;
        }

        if (S_ISDIR(st.st_mode))
        {
            subdirs.push_back(full);
        }
        else if (S_ISREG(st.st_mode) && isImageFile(name))
        {
            out.push_back(full);
        }
    }
    ::closedir(dp);

    std::sort(subdirs.begin(), subdirs.end());
    for (size_t i = 0; i < subdirs.size(); ++i)
    {
        collectImages(subdirs[i], out, depth + 1);
    }
}

} // namespace

BusinessLayer::BusinessLayer(DeviceManager& devices)
    : devices_(devices)
    , security_()
    , ai_()
    , device_(devices, ai_)
    , capture_(devices, ai_)
    , command_(devices)
    , hall_(security_, device_, command_)
{
}

BusinessLayer::~BusinessLayer()
{
    stop();
}

bool BusinessLayer::init()
{
    // 各业务服务的初始化动作在此统一编排；当前服务均为无状态构造，暂无需额外动作。
    LOG_INFO("业务层就绪：大厅 / 安全 / 设备 / 指令 / AI / 单次拍照识别");
    return true;
}

bool BusinessLayer::start()
{
    if (started_)
    {
        return true;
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

    timer_.stop();
    started_ = false;
    LOG_INFO("业务层已停止");
}

bool BusinessLayer::captureOnce(const std::string& cameraId)
{
    const std::vector<std::string> ids = capture_.cameraIds();
    if (ids.empty())
    {
        LOG_ERROR("[拍照] 没有启用的串口相机，检查 config/devices.json 的 enabled 与 type");
        return false;
    }

    LOG_INFO("[拍照] 可用相机 %u 台，本次使用：%s", (unsigned)ids.size(),
             cameraId.empty() ? ids[0].c_str() : cameraId.c_str());

    const CaptureService::Result r = capture_.captureOnce(cameraId, 3000);

    LOG_INFO("[拍照] 汇总：相机=%s 结果=%s 目标数=%d 最高=%s(%.2f) 总耗时=%lldms",
             r.cameraId.c_str(), r.ok ? "成功" : "失败", r.count,
             r.label.empty() ? "NONE" : r.label.c_str(), r.score, r.costMs);
    if (!r.ok && !r.error.empty())
    {
        LOG_ERROR("[拍照] 失败原因：%s", r.error.c_str());
    }
    return r.ok;
}

bool BusinessLayer::captureOld()
{
    const Config&     aiCfg  = ConfigManager::instance().ai();
    const std::string rawDir = Paths::resolve(aiCfg.getString("io.raw_dir", "photo/raw"));

    /*
        批量识别（--capture_old）：不使用相机，只递归扫描 photo/raw/<机位>/...，
        也就是外部设备预先拍好、按机位放入的照片；历史目录 photo/old_photo 不再参与，
        避免把不相关的图片也拿去预测。
        输出路径由 logicalRelPath 镜像到：<结果目录>/<机位>/<子目录>/<原名>.*
    */
    std::vector<std::string> files;
    collectImages(rawDir, files, 0);
    std::sort(files.begin(), files.end());

    if (files.empty())
    {
        LOG_ERROR("[批量] photo/raw 下没有可识别的图片：%s（支持 jpg/jpeg/png/bmp，可含子目录）",
                  rawDir.c_str());
        return false;
    }

    LOG_INFO("[批量] photo/raw 下共 %u 张图片，开始逐张识别（不使用相机）",
             (unsigned)files.size());

    const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();

    int okCount    = 0;
    int failCount  = 0;
    int totalBoxes = 0;

    for (size_t i = 0; i < files.size(); ++i)
    {
        Frame frame;
        frame.sourcePath  = files[i];
        frame.timestampMs = nowMs();

        const std::chrono::steady_clock::time_point tOne = std::chrono::steady_clock::now();
        const AiService::DetectResult det = ai_.detect(frame);
        const long long oneMs =
            (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - tOne)
                .count();

        if (det.ok)
        {
            ++okCount;
            totalBoxes += det.count;
        }
        else
        {
            ++failCount;
        }

        LOG_INFO("[批量] %u/%u %s → %s %d 个目标 最高=%s(%.2f) 用时=%lldms",
                 (unsigned)(i + 1), (unsigned)files.size(),
                 baseNameOf(files[i]).c_str(),
                 det.ok ? "成功" : "失败", det.count,
                 det.label.empty() ? "NONE" : det.label.c_str(), det.score, oneMs);
    }

    const long long costMs = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - t0)
                                 .count();

    LOG_INFO("[批量] 完成：成功 %d 张，失败 %d 张，检出目标合计 %d，总耗时 %lldms",
             okCount, failCount, totalBoxes, costMs);

    return failCount == 0;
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
    const std::string  defectDir      = system.getString("storage.result_defect_dir",
                                                         "photo/result_defect");
    const std::string  archiveDir     = system.getString("storage.archive_dir", "photo/archive");

    const std::vector<std::string> cameras = cameraSubdirs();

    LOG_INFO("存储策略：保留 %d 小时，分区=小时，清理周期=%u ms，相机目录 %u 个",
             retentionHours, cleanupMs, (unsigned)cameras.size());

    timer_.addPeriodic("storage.cleanup", cleanupMs, [rawDir, resultDir, defectDir,
                                                      archiveDir, retentionHours, cameras]() {
        int removed = 0;
        removed += Paths::purgeExpired(rawDir, retentionHours, cameras);
        removed += Paths::purgeExpired(resultDir, retentionHours, cameras);
        removed += Paths::purgeExpired(defectDir, retentionHours, cameras);
        removed += Paths::purgeExpired(archiveDir, retentionHours, cameras);

        if (removed > 0)
        {
            LOG_INFO("存储清理：删除过期小时分区 %d 个", removed);
        }
    }, cleanupOnStart);
}

} // namespace check
