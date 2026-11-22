#include "business_layer/inspection_service.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>

#include "common/config/config_manager.h"
#include "common/log/logger.h"
#include "common/paths/paths.h"
#include "data_layer/database/stub_inspection_record_repository.h"
#include "data_layer/device/conveyor_device.h"

namespace check
{

namespace
{
// 开灯后等光源稳定的时间：LED 本身很快，留一点给频闪与曝光适应。
// 现场若发现图片偏暗/闪烁，先调这里，再考虑改灯。
const int kLightStabilizeMs = 150;

// 等待帧缓冲时的轮询粒度
const int kFramePollMs = 50;

std::string nowStamp()
{
    char buf[32] = {0};
    const std::time_t t = ::time(nullptr);
    std::tm tm;
    ::localtime_r(&t, &tm);
    ::strftime(buf, sizeof(buf), "%Y%m%d%H%M%S", &tm);
    return std::string(buf);
}
} // namespace

InspectionService::InspectionService(DeviceManager& devices, AiService& ai)
    : devices_(devices)
    , ai_(ai)
    , repo_(new StubInspectionRecordRepository(200))
{
}

InspectionService::~InspectionService()
{
    stop();
}

bool InspectionService::start()
{
    if (running_.load())
    {
        return true;
    }

    running_.store(true);
    worker_ = std::thread(&InspectionService::loop, this);

    LOG_INFO("检测流程服务已启动（串口相机 + RKNN 外部推理；传输带仍为桩驱动）");
    return true;
}

void InspectionService::stop()
{
    if (!running_.exchange(false))
    {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.clear();
    }
    cond_.notify_all();

    if (worker_.joinable())
    {
        worker_.join();
    }

    // 停机时必须让机械停下来
    ConveyorDevice* cv = findConveyor();
    if (cv != nullptr && cv->moving())
    {
        cv->stopMotion();
    }

    LOG_INFO("检测流程服务已停止");
}

bool InspectionService::submit(const Request& request)
{
    if (!running_.load())
    {
        LOG_WARN("检测流程服务未启动，拒绝请求");
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (queue_.size() >= 4)
    {
        LOG_WARN("检测请求队列已满（4），丢弃本次请求");
        return false;
    }
    queue_.push_back(request);
    cond_.notify_one();
    return true;
}

bool InspectionService::submitCommand(const BusinessMessage& message)
{
    Request request;
    request.trigger = message.source.empty() ? "internal" : message.source;

    const nlohmann::json& payload = message.payload;
    if (payload.is_object())
    {
        nlohmann::json::const_iterator it = payload.find("workpieceId");
        if (it != payload.end() && it->is_string())
        {
            request.workpieceId = it->get<std::string>();
        }

        it = payload.find("dryRun");
        if (it != payload.end() && it->is_boolean())
        {
            request.dryRun = it->get<bool>();
        }
    }

    return submit(request);
}

bool InspectionService::runSync(const Request& request)
{
    if (busy_.load())
    {
        LOG_WARN("检测流程正在执行，忽略同步请求");
        return false;
    }
    return execute(request);
}

void InspectionService::loop()
{
    while (running_.load())
    {
        Request request;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cond_.wait(lock, [this]() { return !running_.load() || !queue_.empty(); });
            if (!running_.load())
            {
                break;
            }
            request = queue_.front();
            queue_.pop_front();
        }

        busy_.store(true);
        execute(request);
        busy_.store(false);
    }
}

// ---------------------------------------------------------------- 流程编排

bool InspectionService::execute(const Request& request)
{
    const Config& system = ConfigManager::instance().system();
    const Config& aiCfg  = ConfigManager::instance().ai();

    // ---- 取关键设备：传输带必须存在，否则整条流程没有意义 ----
    ConveyorDevice* conveyor = findConveyor();
    if (conveyor == nullptr)
    {
        LOG_ERROR("检测流程中止：未找到传输带设备（devices.json 中 type=CONVEYOR 且 enabled=true）");
        return false;
    }

    const std::vector<DeviceBase*> cameras = orderedCameras();
    if (cameras.empty())
    {
        LOG_ERROR("检测流程中止：没有可用的相机设备");
        return false;
    }

    const ConveyorSpec& cv = conveyor->conveyorSpec();
    const int waitScale   = request.dryRun ? 0 : 1;   // dryRun 时所有等待归零

    const int forwardMs  = cv.forwardMs  * waitScale;
    const int reverseMs  = cv.reverseMs  * waitScale;
    const int settleMs   = cv.settleMs   * waitScale;
    const int repeatGap  = cv.repeatGapMs * waitScale;

    // ---- 检测节拍：上一件结束到下一件开始的最小间隔 ----
    if (repeatGap > 0 && lastFinishMs_ > 0)
    {
        const uint64_t elapsed = nowMs() - lastFinishMs_;
        if (elapsed < (uint64_t)repeatGap)
        {
            sleepMs((int)((uint64_t)repeatGap - elapsed));
        }
    }

    const std::string recordId = nextRecordId();
    const std::string boxId    = system.getString("box.id", "-");
    const std::string resultDir  = aiCfg.getString("io.result_dir", "photo/result");
    const std::string archiveDir = aiCfg.getString("io.archive_dir", "photo/archive");
    const int         minDefect  = aiCfg.getInt("judge.min_defect_count", 1);

    // 置信度是小数，Config 只提供 getInt/getBool，这里直接读原始 JSON
    float minConfidence = 0.35f;
    {
        const nlohmann::json& raw = aiCfg.raw();
        nlohmann::json::const_iterator judge = raw.find("judge");
        if (judge != raw.end() && judge->is_object())
        {
            nlohmann::json::const_iterator conf = judge->find("min_confidence");
            if (conf != judge->end() && conf->is_number())
            {
                minConfidence = conf->get<float>();
            }
        }
    }

    InspectionRecord record;
    record.id          = recordId;
    record.boxId       = boxId;
    record.workpieceId = request.workpieceId;
    record.trigger     = request.trigger;
    record.startedMs   = nowMs();

    LOG_INFO("[检测] 开始 id=%s 工件=%s 触发=%s 机位=%u dryRun=%d",
             record.id.c_str(),
             record.workpieceId.empty() ? "-" : record.workpieceId.c_str(),
             record.trigger.c_str(), (unsigned)cameras.size(), (int)request.dryRun);

    // ---- 阶段 1：送料 ----
    LOG_INFO("[检测] 1/5 送料：正转 %d ms", forwardMs);
    if (!conveyor->forward())
    {
        LOG_ERROR("[检测] 传送带正转下发失败，流程中止");
        return false;
    }
    if (!sleepMs(forwardMs))
    {
        conveyor->stopMotion();
        return false;
    }
    conveyor->stopMotion();

    LOG_INFO("[检测] 1/5 到位停稳 %d ms", settleMs);
    if (!sleepMs(settleMs))
    {
        return false;
    }

    // ---- 阶段 2：逐机位拍照 ----
    LOG_INFO("[检测] 2/5 四机位轮流拍照");

    bool allCaptured = true;

    for (size_t i = 0; i < cameras.size(); ++i)
    {
        DeviceBase* camera = cameras[i];
        const std::string dir = camera->config().image.subdir;

        InspectionItem item;
        item.cameraId  = camera->id();
        item.cameraDir = dir;

        // 2.1 开本机位的灯
        if (!switchLight(camera, true))
        {
            LOG_WARN("[检测] 机位 %s 开灯失败，继续拍照", dir.c_str());
        }
        sleepMs(kLightStabilizeMs * waitScale);

        // 2.2 拍照并等帧就绪（dryRun 不等超时，否则自检会被拖到 4×timeout）
        Frame frame;
        const int timeoutMs = camera->config().camera.timeoutMs;
        const bool got = captureFrame(camera, request.dryRun ? 0 : timeoutMs, frame);

        // 2.3 立刻关灯：省电、避免影响下一个机位
        switchLight(camera, false);

        // dryRun 用空帧把"识别 → 判定 → 入库"也走一遍
        if (!got && !request.dryRun)
        {
            LOG_ERROR("[检测] 机位 %s 未取到图像（检查相机是否插好/被占用）", dir.c_str());
            item.qualified   = false;
            item.defectCount = 0;
            item.label       = "NO_IMAGE";
            item.detail      = "{\"error\":\"no_frame\"}";
            allCaptured = false;
            record.items.push_back(item);
            continue;
        }
        if (!got)
        {
            // dryRun 且确实没有硬件：不调推理（否则每次自检都刷一堆"推理失败"）
            LOG_WARN("[检测] dryRun: 机位 %s 无图像，跳过识别", dir.c_str());
            item.qualified   = true;
            item.defectCount = 0;
            item.label       = "SKIP";
            item.detail      = "{\"dry_run\":true}";
            record.items.push_back(item);
            continue;
        }

        // ---- 阶段 3：识别 ----
        AiService::DetectResult result = ai_.detect(frame);

        item.topScore = result.score;
        item.label    = result.label;
        item.detail   = result.detail;
        item.defectCount = result.count;
        item.resultText  = result.resultText;

        // 判定口径：缺陷数达到下限且置信度达标 → 该机位 NG
        // 推理本身失败（result.ok=false）时不敢放行，同样按 NG 处理
        const bool defect = (result.count >= minDefect) && (result.score >= minConfidence);
        item.qualified = result.ok && !defect;

        const std::string stem = record.id + "_" + dir;
        // 结果图：AI 归档回来的画框图；AI 未产出时退化为"预期路径"（便于排查）
        item.resultImage = result.resultImage.empty()
                               ? imagePath(resultDir, dir, stem, "png")
                               : result.resultImage;
        // 原图：相机落盘的真实文件，记录直接指向它（后续做 raw→archive 搬运时只改这里）
        item.archiveImage = (!frame.sourcePath.empty())
                                ? frame.sourcePath
                                : imagePath(archiveDir, dir, stem, "jpg");

        LOG_INFO("[检测] 机位 %s: 识别 ok=%d label=%s score=%.2f count=%d → %s",
                 dir.c_str(), (int)result.ok, result.label.c_str(),
                 result.score, result.count, item.qualified ? "OK" : "NG");

        record.items.push_back(item);

        // 机位之间的间隔（最后一个不用等）
        if (i + 1 < cameras.size())
        {
            sleepMs(camera->config().camera.interCameraGapMs * waitScale);
        }
    }

    // ---- 阶段 4：汇总判定 ----
    record.defectCount = 0;
    record.qualified   = allCaptured;

    for (size_t i = 0; i < record.items.size(); ++i)
    {
        record.defectCount += record.items[i].defectCount;
        if (!record.items[i].qualified)
        {
            record.qualified = false;
        }
    }
    record.finishedMs = nowMs();

    const uint64_t costMs = record.finishedMs - record.startedMs;
    LOG_INFO("[检测] 3/5 汇总：%s 缺陷数=%d 机位=%u 用时=%llu ms",
             record.qualified ? "OK" : "NG", record.defectCount,
             (unsigned)record.items.size(), (unsigned long long)costMs);

    // ---- 阶段 5：入库 ----
    if (!repo_->save(record))
    {
        LOG_ERROR("[检测] 记录入库失败 id=%s（不影响本次判定）", record.id.c_str());
    }

    {
        std::lock_guard<std::mutex> lock(mutexLast_);
        last_ = record;
    }
    lastFinishMs_ = record.finishedMs;

    // ---- 阶段 5.2：NG 或配置要求 → 反转退料 ----
    if (!record.qualified || cv.autoReturn)
    {
        LOG_INFO("[检测] 4/5 退料：反转 %d ms（%s）", reverseMs,
                 record.qualified ? "配置 auto_return" : "NG 必须退出");

        if (conveyor->reverse())
        {
            if (sleepMs(reverseMs))
            {
                conveyor->stopMotion();
            }
        }
        else
        {
            LOG_ERROR("[检测] 传送带反转下发失败");
        }
    }

    LOG_INFO("[检测] 5/5 完成 id=%s 结论=%s", record.id.c_str(),
             record.qualified ? "OK" : "NG");
    return true;
}

// ---------------------------------------------------------------- 设备辅助

ConveyorDevice* InspectionService::findConveyor()
{
    const std::vector<DeviceId> ids = devices_.ids();
    for (size_t i = 0; i < ids.size(); ++i)
    {
        DeviceBase* dev = devices_.get(ids[i]);
        if (dev != nullptr && dev->type() == DeviceType::CONVEYOR)
        {
            return ConveyorDevice::from(dev);
        }
    }
    return nullptr;
}

std::vector<DeviceBase*> InspectionService::orderedCameras() const
{
    std::vector<DeviceBase*> out;

    const std::vector<DeviceId> ids = devices_.ids();
    for (size_t i = 0; i < ids.size(); ++i)
    {
        DeviceBase* dev = devices_.get(ids[i]);
        if (dev == nullptr || dev->type() != DeviceType::SERIAL_CAMERA)
        {
            continue;
        }
        if (!dev->config().enabled)
        {
            continue;
        }
        out.push_back(dev);
    }

    // 按 inspect_order 升序；未指定（0）的排最后，同序按 id 稳定排序
    std::stable_sort(out.begin(), out.end(),
                     [](DeviceBase* a, DeviceBase* b) {
                         const int oa = a->config().inspectOrder;
                         const int ob = b->config().inspectOrder;
                         const int ra = (oa > 0) ? oa : 1000;
                         const int rb = (ob > 0) ? ob : 1000;
                         if (ra != rb)
                         {
                             return ra < rb;
                         }
                         return a->id() < b->id();
                     });
    return out;
}

bool InspectionService::switchLight(DeviceBase* camera, bool on)
{
    if (camera == nullptr)
    {
        return false;
    }

    const std::string lightId = camera->config().lightId;
    if (lightId.empty())
    {
        LOG_DEBUG("相机 %s 未配置 light_id，跳过灯光控制", camera->id().c_str());
        return true;
    }

    DeviceBase* light = devices_.get(lightId);
    if (light == nullptr)
    {
        LOG_WARN("相机 %s 对应的灯 %s 不存在", camera->id().c_str(), lightId.c_str());
        return false;
    }

    return light->writeCommand(on ? "ON" : "OFF");
}

bool InspectionService::captureFrame(DeviceBase* camera, int timeoutMs, Frame& frame)
{
    if (camera == nullptr)
    {
        return false;
    }

    // 下发拍照。真实驱动（SerialCameraDevice）在命令内部同步完成
    // "拍照 → 读图 → 落盘 → 发布帧"，返回时帧已经在缓冲里。
    if (!camera->writeCommand("CAPTURE"))
    {
        LOG_WARN("相机 %s 拍照指令下发失败", camera->id().c_str());
    }

    // 先立刻取一次：同步驱动一次就能命中，不必空等一个轮询周期
    if (devices_.frameBuffer().get(camera->id(), frame) && !frame.data.empty())
    {
        return true;
    }

    int waited = 0;
    while (waited < timeoutMs)
    {
        if (!sleepMs(kFramePollMs))
        {
            return false;
        }
        waited += kFramePollMs;

        if (devices_.frameBuffer().get(camera->id(), frame) && !frame.data.empty())
        {
            return true;
        }
    }
    return false;
}

bool InspectionService::sleepMs(int ms)
{
    if (ms <= 0)
    {
        return true;
    }

    int waited = 0;
    while (waited < ms)
    {
        const int step = (ms - waited) > 50 ? 50 : (ms - waited);
        std::this_thread::sleep_for(std::chrono::milliseconds(step));
        waited += step;

        // 仅异步模式（有工作线程）时才受 running_ 控制
        if (worker_.joinable() && !running_.load())
        {
            return false;
        }
    }
    return true;
}

std::string InspectionService::nextRecordId() const
{
    static std::atomic<unsigned> seq(0);
    char buf[64] = {0};
    ::snprintf(buf, sizeof(buf), "WP%s%03u", nowStamp().c_str(), seq++ % 1000);
    return std::string(buf);
}

std::string InspectionService::imagePath(const std::string& relBase,
                                         const std::string& cameraDir,
                                         const std::string& stem,
                                         const char* ext) const
{
    const std::string dir = Paths::hourlyDir(relBase, cameraDir);
    return dir + "/" + stem + "." + ext;
}

// ---------------------------------------------------------------- 查询

bool InspectionService::recent(size_t limit, std::vector<InspectionRecord>& out) const
{
    return repo_->queryRecent(limit, out);
}

size_t InspectionService::recordCount() const
{
    return repo_->count();
}

InspectionRecord InspectionService::lastRecord() const
{
    std::lock_guard<std::mutex> lock(mutexLast_);
    return last_;
}

} // namespace check
