#include "business_layer/business_layer.h"

#include <dirent.h>
#include <pthread.h>
#include <sched.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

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

/*
    批量并行识别辅助：
      - 每个 worker 需要独占的 runtime 目录（demo 把 out.<格式>/out_defect.<格式> 写到 cwd）；
      - 优先放 /dev/shm（tmpfs），创建失败退回 /tmp；
      - 绑核用 pthread_setaffinity_np，主线程留在 CPU0，worker 用其余核。
*/
bool ensureDirSimple(const std::string& path)
{
    struct stat st;
    if (::stat(path.c_str(), &st) == 0)
    {
        return S_ISDIR(st.st_mode);
    }
    return ::mkdir(path.c_str(), 0755) == 0;
}

void removeSlotDir(const std::string& dir)
{
    if (dir.empty())
    {
        return;
    }
    // 结果图格式可配（默认 jpg，可改 png），两种扩展名的 demo 输出都要清掉，否则 rmdir 失败会残留目录
    static const char* kOutFiles[] = {
        "/out.png", "/out_defect.png", "/out.jpg", "/out_defect.jpg",
    };
    for (size_t i = 0; i < sizeof(kOutFiles) / sizeof(kOutFiles[0]); ++i)
    {
        const std::string f = dir + kOutFiles[i];
        ::unlink(f.c_str());
    }
    ::rmdir(dir.c_str());
}

void pinCurrentThreadToCpu(int cpu)
{
    if (cpu < 0)
    {
        return;
    }
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    ::pthread_setaffinity_np(::pthread_self(), sizeof(set), &set);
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

bool BusinessLayer::inferBatch(const std::string& positionFilter)
{
    const Config&     aiCfg  = ConfigManager::instance().ai();
    const std::string rawDir = Paths::resolve(aiCfg.getString("io.raw_dir", "photo/raw"));

    /*
        批量识别（--infer）：不使用相机，只递归扫描 photo/raw/<机位>/...，
        也就是外部设备预先拍好、按机位放入的照片；历史目录 photo/old_photo 不再参与，
        避免把不相关的图片也拿去预测。
        --position <机位>：只扫描 rawDir/<机位>/，不移动/不读取其它机位原图；
        输出相对路径仍以 rawDir 为基准，因此仍归档到 <结果目录>/<机位>/...。
    */
    std::string scanDir = rawDir;
    if (!positionFilter.empty())
    {
        bool nameOk = true;
        for (size_t i = 0; i < positionFilter.size(); ++i)
        {
            const unsigned char c = (unsigned char)positionFilter[i];
            if (!(std::isalnum(c) || c == '_' || c == '-'))
            {
                nameOk = false;
                break;
            }
        }
        if (!nameOk)
        {
            LOG_ERROR("[批量] --position 机位名不合法：%s（只允许字母/数字/_/-）",
                      positionFilter.c_str());
            return false;
        }
        scanDir = rawDir + "/" + positionFilter;
        struct stat st;
        if (::stat(scanDir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode))
        {
            LOG_ERROR("[批量] 指定机位目录不存在：%s", scanDir.c_str());
            return false;
        }
    }

    std::vector<std::string> files;
    collectImages(scanDir, files, 0);
    std::sort(files.begin(), files.end());

    if (files.empty())
    {
        if (!positionFilter.empty())
        {
            LOG_ERROR("[批量] 机位 %s 下没有可识别的图片：%s（支持 jpg/jpeg/png/bmp，可含子目录）",
                      positionFilter.c_str(), scanDir.c_str());
        }
        else
        {
            LOG_ERROR("[批量] photo/raw 下没有可识别的图片：%s（支持 jpg/jpeg/png/bmp，可含子目录）",
                      rawDir.c_str());
        }
        return false;
    }

    // 并行前先把推理通道初始化好，避免多个 worker 首次同时 checkEngine()
    if (!ai_.ready())
    {
        LOG_ERROR("[批量] AI 推理通道未就绪，批量识别中止");
        return false;
    }

    /*
        worker 数量与绑核：
          - ai.json batch.workers 默认 3；
          - 绑核开启时最多用 (CPU 总数 - 1)，留 1 核给主进程/日志/系统；
          - 4 核 → 3 个 worker 绑 CPU1/2/3，主线程绑 CPU0；
          - 关闭绑核或单核机器时退化为可用核数/1。
    */
    int   cfgWorkers = aiCfg.getInt("batch.workers", 3);
    const bool pinCpus = aiCfg.getBool("batch.pin_cpus", true);
    long  ncpu = ::sysconf(_SC_NPROCESSORS_ONLN);
    if (ncpu < 1)
    {
        ncpu = 1;
    }
    if (cfgWorkers < 1)
    {
        cfgWorkers = 1;
    }

    const bool reserveMainCore = pinCpus && ncpu > 1;
    int        maxWorkers      = reserveMainCore ? (int)ncpu - 1 : (int)ncpu;
    if (maxWorkers < 1)
    {
        maxWorkers = 1;
    }
    int workers = cfgWorkers < maxWorkers ? cfgWorkers : maxWorkers;
    if (workers > (int)files.size())
    {
        workers = (int)files.size();
    }
    if (workers < 1)
    {
        workers = 1;
    }

    // 每个 worker 独立的临时 cwd（优先 /dev/shm，失败退回 /tmp）
    const std::string pidTag = std::to_string((long long)::getpid());
    std::string batchBase = "/dev/shm/check_test_batch_" + pidTag;
    if (!ensureDirSimple(batchBase))
    {
        batchBase = "/tmp/check_test_batch_" + pidTag;
        if (!ensureDirSimple(batchBase))
        {
            LOG_ERROR("[批量] 无法创建 worker 临时目录：%s", batchBase.c_str());
            return false;
        }
    }

    std::vector<std::string> slotDirs((size_t)workers);
    for (int i = 0; i < workers; ++i)
    {
        slotDirs[(size_t)i] = batchBase + "/w" + std::to_string(i);
        if (!ensureDirSimple(slotDirs[(size_t)i]))
        {
            LOG_ERROR("[批量] 无法创建 worker 临时目录：%s", slotDirs[(size_t)i].c_str());
            for (int k = 0; k < i; ++k)
            {
                removeSlotDir(slotDirs[(size_t)k]);
            }
            ::rmdir(batchBase.c_str());
            return false;
        }
    }

    // 主线程绑 CPU0（有预留核时），跑完恢复原亲和性
    cpu_set_t savedAffinity;
    bool      restoreAffinity = false;
    if (reserveMainCore)
    {
        CPU_ZERO(&savedAffinity);
        if (::pthread_getaffinity_np(::pthread_self(), sizeof(savedAffinity),
                                     &savedAffinity) == 0)
        {
            cpu_set_t mainSet;
            CPU_ZERO(&mainSet);
            CPU_SET(0, &mainSet);
            if (::pthread_setaffinity_np(::pthread_self(), sizeof(mainSet), &mainSet) == 0)
            {
                restoreAffinity = true;
            }
        }
    }

    std::string cpuDesc;
    if (pinCpus)
    {
        for (int i = 0; i < workers; ++i)
        {
            if (i > 0)
            {
                cpuDesc += ",";
            }
            cpuDesc += std::to_string(reserveMainCore ? (1 + i) : i);
        }
    }
    else
    {
        cpuDesc = "未绑核";
    }

    if (positionFilter.empty())
    {
        LOG_INFO("[批量] photo/raw 下共 %u 张图片，%d 个 worker 并行识别（推理核 CPU %s，主线程留 CPU0）",
                 (unsigned)files.size(), workers, cpuDesc.c_str());
    }
    else
    {
        LOG_INFO("[批量] 机位 %s 下共 %u 张图片，%d 个 worker 并行识别（推理核 CPU %s，主线程留 CPU0）",
                 positionFilter.c_str(), (unsigned)files.size(), workers, cpuDesc.c_str());
    }

    const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();

    std::atomic<size_t> nextIndex(0);
    std::atomic<int>    okCount(0);
    std::atomic<int>    failCount(0);
    std::atomic<int>    totalBoxes(0);

    auto workerFn = [&](int slot) {
        if (pinCpus)
        {
            pinCurrentThreadToCpu(reserveMainCore ? (1 + slot) : slot);
        }

        for (;;)
        {
            const size_t idx = nextIndex.fetch_add(1);
            if (idx >= files.size())
            {
                break;
            }

            Frame frame;
            frame.sourcePath  = files[idx];
            frame.timestampMs = nowMs();

            const std::chrono::steady_clock::time_point tOne = std::chrono::steady_clock::now();
            const AiService::DetectResult det =
                ai_.detectInDir(frame, slotDirs[(size_t)slot], slot);
            const long long oneMs =
                (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - tOne)
                    .count();

            if (det.ok)
            {
                okCount.fetch_add(1);
                totalBoxes.fetch_add(det.count);
            }
            else
            {
                failCount.fetch_add(1);
            }

            LOG_INFO("[批量][w%d] %u/%u %s → %s %d 个目标 最高=%s(%.2f) 用时=%lldms",
                     slot, (unsigned)(idx + 1), (unsigned)files.size(),
                     baseNameOf(files[idx]).c_str(),
                     det.ok ? "成功" : "失败", det.count,
                     det.label.empty() ? "NONE" : det.label.c_str(), det.score, oneMs);
        }
    };

    std::vector<std::thread> threads;
    threads.reserve((size_t)workers);
    for (int i = 0; i < workers; ++i)
    {
        threads.emplace_back(workerFn, i);
    }
    for (size_t i = 0; i < threads.size(); ++i)
    {
        threads[i].join();
    }

    if (restoreAffinity)
    {
        ::pthread_setaffinity_np(::pthread_self(), sizeof(savedAffinity), &savedAffinity);
    }

    // 清理 worker 临时目录及本轮临时策略（正常已在 detect 内删除）
    for (int i = 0; i < workers; ++i)
    {
        removeSlotDir(slotDirs[(size_t)i]);
    }
    ::rmdir(batchBase.c_str());

    const long long costMs = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - t0)
                                 .count();

    LOG_INFO("[批量] 完成：成功 %d 张，失败 %d 张，检出目标合计 %d，总耗时 %lldms（%d workers，CPU %s）",
             okCount.load(), failCount.load(), totalBoxes.load(), costMs, workers, cpuDesc.c_str());

    return failCount.load() == 0;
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
