#include "business_layer/inspection_service.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>

#include "common/app/app.h"
#include "common/config/config_manager.h"
#include "common/log/logger.h"
#include "common/paths/paths.h"
#include "data_layer/database/stub_inspection_record_repository.h"
#include "data_layer/device/conveyor_device.h"
#include "data_layer/device/probe_device.h"

namespace check
{

namespace
{
// 开灯后等光源稳定的时间：LED 本身很快，留一点给频闪与曝光适应。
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
    const Config& system = ConfigManager::instance().system();

    // 自动流程开关：--inspect / --selftest 是"跑一遍就退出"的验证入口，
    // 不能让常驻流程线程同时抢设备，因此这两种模式下强制关闭。
    const bool cliBusy = App::options().inspect || App::options().selfTest;
    autoFlow_ = system.getBool("flow.enabled", true) && !cliBusy;

    conveyorId_     = system.getString("flow.conveyor_id", "conveyor_main");
    inletProbeId_   = system.getString("flow.inlet_probe_id", "probe_inlet");
    stationProbeId_ = system.getString("flow.station_probe_id", "probe_station");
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

    if (autoFlow_)
    {
        flowThread_ = std::thread(&InspectionService::flowLoop, this);
        LOG_INFO("检测流程服务已启动（自动流程：探头触发 → 送料 → 四机位拍照 → 判定 → 退料/送出）");
    }
    else
    {
        worker_ = std::thread(&InspectionService::loop, this);
        LOG_INFO("检测流程服务已启动（单次模式：等待 cmd.inspect.start 或 --inspect）");
    }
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
    if (flowThread_.joinable())
    {
        flowThread_.join();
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
    if (autoFlow_)
    {
        // 自动流程独占探头与传输带，手动投递会造成两套流程抢电机
        LOG_WARN("自动流程运行中，忽略手动检测请求（trigger=%s）", request.trigger.c_str());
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
    if (flowThreadRunning_.load())
    {
        LOG_WARN("自动流程正在运行，拒绝同步检测（先停止自动流程）");
        return false;
    }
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

// ---------------------------------------------------------------- 自动流程

InspectionFlow::Config InspectionService::flowConfig()
{
    InspectionFlow::Config cfg;

    ConveyorDevice* conveyor = findConveyor();
    if (conveyor == nullptr)
    {
        return cfg;
    }

    const ConveyorSpec& cv = conveyor->conveyorSpec();
    cfg.forwardTimeoutMs = cv.forwardTimeoutMs;
    cfg.reverseTimeoutMs = cv.reverseTimeoutMs;
    cfg.ejectTimeoutMs   = cv.ejectTimeoutMs;
    cfg.removalConfirmMs = cv.removalConfirmMs;
    cfg.reverseMinMs     = cv.reverseMinMs;
    cfg.faultRecoverMs   = cv.faultRecoverMs;
    return cfg;
}

ProbeDevice* InspectionService::findProbe(const std::string& preferId, int fallbackOrder)
{
    DeviceBase* dev = preferId.empty() ? nullptr : devices_.get(preferId);
    ProbeDevice* probe = ProbeDevice::from(dev);
    if (probe != nullptr)
    {
        return probe;
    }

    // 配置里没写 id，或 id 对不上时，按装载顺序取第 fallbackOrder 个探头
    int index = 0;
    const std::vector<DeviceId> ids = devices_.ids();
    for (size_t i = 0; i < ids.size(); ++i)
    {
        ProbeDevice* candidate = ProbeDevice::from(devices_.get(ids[i]));
        if (candidate == nullptr || !candidate->config().enabled)
        {
            continue;
        }
        if (index == fallbackOrder)
        {
            return candidate;
        }
        ++index;
    }
    return nullptr;
}

void InspectionService::setFlowDeps(const FlowDeps& deps)
{
    deps_ = deps;
    depsInjected_ = true;
    LOG_INFO("检测流程已切换为仿真信号源（探头与电机动作由外部注入）");
}

void InspectionService::applyMotion(int motion, int& lastMotion)
{
    if (motion == lastMotion)
    {
        return;
    }
    lastMotion = motion;

    if (depsInjected_ && deps_.motion)
    {
        deps_.motion(motion);
        return;
    }

    ConveyorDevice* conveyor = findConveyor();
    if (conveyor == nullptr)
    {
        return;
    }

    if (motion > 0)
    {
        conveyor->forward();
    }
    else if (motion < 0)
    {
        conveyor->reverse();
    }
    else
    {
        conveyor->stopMotion();
    }
}

void InspectionService::flowLoop()
{
    ConveyorDevice* conveyor = findConveyor();
    ProbeDevice*    inletProbe = nullptr;
    ProbeDevice*    stationProbe = nullptr;

    if (!depsInjected_)
    {
        inletProbe   = findProbe(inletProbeId_, 0);
        stationProbe = findProbe(stationProbeId_, 1);
    }

    if (conveyor == nullptr && !depsInjected_)
    {
        LOG_ERROR("[流程] 自动流程未启动：devices.json 中找不到传输带（type=CONVEYOR 且 enabled=true）");
        flowThreadRunning_.store(false);
        return;
    }
    if (!depsInjected_ && (inletProbe == nullptr || stationProbe == nullptr))
    {
        LOG_ERROR("[流程] 自动流程未启动：探头不足（入口=%s 检测位=%s），"
                  "请检查 devices.json 中 type=PROBE 的两台设备是否 enabled",
                  inletProbeId_.c_str(), stationProbeId_.c_str());
        flowThreadRunning_.store(false);
        return;
    }

    const ConveyorSpec cv = (conveyor != nullptr) ? conveyor->conveyorSpec() : ConveyorSpec();
    const InspectionFlow::Config cfg = flowConfig();
    const int tickMs = ConfigManager::instance().system().getInt("flow.tick_ms", 20);

    flowThreadRunning_.store(true);
    LOG_INFO("[流程] 自动流程启动：入口=%s 检测位=%s 节拍=%d ms "
             "（送料上限 %d ms / 退回上限 %d ms / 拿走确认 %d ms）",
             inletProbe != nullptr ? inletProbe->id().c_str() : "inject",
             stationProbe != nullptr ? stationProbe->id().c_str() : "inject",
             tickMs, cfg.forwardTimeoutMs, cfg.reverseTimeoutMs, cfg.removalConfirmMs);

    int lastMotion = 0;

    while (running_.load())
    {
        InspectionFlow::Input in;
        in.nowMs = nowMs();

        if (depsInjected_)
        {
            if (deps_.probeActive)
            {
                in.inlet   = deps_.probeActive("inlet");
                in.station = deps_.probeActive("station");
            }
            if (deps_.probeEdges)
            {
                in.inletEdges   = deps_.probeEdges("inlet");
                in.stationEdges = deps_.probeEdges("station");
            }
        }
        else
        {
            in.inlet        = inletProbe->active();
            in.station      = stationProbe->active();
            in.inletEdges   = inletProbe->edges();
            in.stationEdges = stationProbe->edges();
        }

        InspectionFlow::Output out;
        {
            std::lock_guard<std::mutex> lock(flowMutex_);
            out = flow_.tick(in, cfg);
        }

        if (out.stateChanged)
        {
            LOG_INFO("[流程] 状态 → %s（P1=%d P2=%d 入口沿=%u 检测位沿=%u）",
                     InspectionFlow::name(flowState()), (int)in.inlet,
                     (int)in.station, (unsigned)in.inletEdges,
                     (unsigned)in.stationEdges);
        }
        if (out.alarm)
        {
            LOG_ERROR("[流程] 故障：机械动作超时，已停电机（%d ms 后自动回空闲，请检查探头/卡料）",
                      cfg.faultRecoverMs);
        }

        applyMotion(out.motion, lastMotion);

        if (out.startInspection)
        {
            // 停稳再拍，避免运动模糊
            if (!sleepMs(flowDryRun_.load() ? 0 : cv.settleMs))
            {
                break;
            }

            busy_.store(true);
            InspectionRecord record;
            const bool qualified = inspectStation(record, flowDryRun_.load());
            busy_.store(false);

            {
                std::lock_guard<std::mutex> lock(flowMutex_);
                flow_.onInspectionDone(qualified, nowMs());
            }
            LOG_INFO("[流程] 判定完成 id=%s → %s", record.id.c_str(),
                     qualified ? "合格，送出" : "不合格，退回");
        }

        if (!sleepMs(tickMs))
        {
            break;
        }
    }

    // 线程退出前必须让机械停下
    if (lastMotion != 0)
    {
        applyMotion(0, lastMotion);
    }

    flowThreadRunning_.store(false);
    LOG_INFO("[流程] 自动流程线程已退出");
}

InspectionFlow::State InspectionService::flowState() const
{
    std::lock_guard<std::mutex> lock(flowMutex_);
    return flow_.state();
}

// ---------------------------------------------------------------- 流程编排

bool InspectionService::execute(const Request& request)
{
    ConveyorDevice* conveyor = findConveyor();
    if (conveyor == nullptr)
    {
        LOG_ERROR("检测流程中止：未找到传输带设备（devices.json 中 type=CONVEYOR 且 enabled=true）");
        return false;
    }
    if (orderedCameras().empty())
    {
        LOG_ERROR("检测流程中止：没有可用的相机设备");
        return false;
    }

    const ConveyorSpec& cv = conveyor->conveyorSpec();
    const int waitScale = request.dryRun ? 0 : 1;
    const int forwardMs = cv.forwardMs * waitScale;
    const int settleMs  = cv.settleMs * waitScale;
    const int reverseMs = cv.reverseMs * waitScale;
    const int repeatGap = cv.repeatGapMs * waitScale;

    if (repeatGap > 0 && lastFinishMs_ > 0)
    {
        const uint64_t elapsed = nowMs() - lastFinishMs_;
        if (elapsed < (uint64_t)repeatGap)
        {
            sleepMs((int)((uint64_t)repeatGap - elapsed));
        }
    }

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

    InspectionRecord record;
    record.workpieceId = request.workpieceId;
    record.trigger     = request.trigger;

    const bool qualified = inspectStation(record, request.dryRun);

    // 单次模式仍按配置决定是否反转退出（自动流程由状态机决定，不走这里）
    if (!qualified || cv.autoReturn)
    {
        LOG_INFO("[检测] 4/5 退料：反转 %d ms（%s）", reverseMs,
                 qualified ? "配置 auto_return" : "NG 必须退出");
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
             qualified ? "OK" : "NG");
    return true;
}

// ---------------------------------------------------------------- 拍照 + 判定

bool InspectionService::inspectStation(InspectionRecord& record, bool dryRun)
{
    const Config& system = ConfigManager::instance().system();
    const Config& aiCfg  = ConfigManager::instance().ai();

    const std::vector<DeviceBase*> cameras = orderedCameras();
    if (cameras.empty())
    {
        LOG_ERROR("[检测] 没有可用的相机设备，本次判定按 NG 处理");
        return false;
    }

    const int waitScale = dryRun ? 0 : 1;

    record.id          = record.id.empty() ? nextRecordId() : record.id;
    record.boxId       = system.getString("box.id", "-");
    record.trigger     = record.trigger.empty() ? "probe" : record.trigger;
    record.startedMs   = nowMs();
    if (record.workpieceId.empty() && autoFlow_)
    {
        record.workpieceId = nextFlowWorkpieceId();
    }

    const std::string resultDir  = aiCfg.getString("io.result_dir", "photo/result");
    const std::string archiveDir = aiCfg.getString("io.archive_dir", "photo/archive");
    const int         minDefect  = aiCfg.getInt("judge.min_defect_count", 1);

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

    LOG_INFO("[检测] 开始 id=%s 工件=%s 触发=%s 机位=%u dryRun=%d",
             record.id.c_str(),
             record.workpieceId.empty() ? "-" : record.workpieceId.c_str(),
             record.trigger.c_str(), (unsigned)cameras.size(), (int)dryRun);

    LOG_INFO("[检测] 2/5 四机位轮流拍照");
    bool allCaptured = true;

    for (size_t i = 0; i < cameras.size(); ++i)
    {
        DeviceBase* camera = cameras[i];
        const std::string dir = camera->config().image.subdir;

        InspectionItem item;
        item.cameraId  = camera->id();
        item.cameraDir = dir;

        if (!switchLight(camera, true))
        {
            LOG_WARN("[检测] 机位 %s 开灯失败，继续拍照", dir.c_str());
        }
        sleepMs(kLightStabilizeMs * waitScale);

        Frame frame;
        const int timeoutMs = camera->config().camera.timeoutMs;
        const bool got = captureFrame(camera, dryRun ? 0 : timeoutMs, frame);

        switchLight(camera, false);

        if (!got && !dryRun)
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
            LOG_WARN("[检测] dryRun: 机位 %s 无图像，跳过识别", dir.c_str());
            item.qualified   = true;
            item.defectCount = 0;
            item.label       = "SKIP";
            item.detail      = "{\"dry_run\":true}";
            record.items.push_back(item);
            continue;
        }

        AiService::DetectResult result = ai_.detect(frame);

        item.topScore    = result.score;
        item.label       = result.label;
        item.detail      = result.detail;
        item.defectCount = result.count;
        item.resultText  = result.resultText;

        // 判定口径：缺陷数达到下限且置信度达标 → 该机位 NG
        // 推理本身失败（result.ok=false）时不敢放行，同样按 NG 处理
        const bool defect = (result.count >= minDefect) && (result.score >= minConfidence);
        item.qualified = result.ok && !defect;

        const std::string stem = record.id + "_" + dir;
        item.resultImage = result.resultImage.empty()
                               ? imagePath(resultDir, dir, stem, "png")
                               : result.resultImage;
        item.archiveImage = (!frame.sourcePath.empty())
                                ? frame.sourcePath
                                : imagePath(archiveDir, dir, stem, "jpg");

        LOG_INFO("[检测] 机位 %s: 识别 ok=%d label=%s score=%.2f count=%d → %s",
                 dir.c_str(), (int)result.ok, result.label.c_str(),
                 result.score, result.count, item.qualified ? "OK" : "NG");

        record.items.push_back(item);

        if (i + 1 < cameras.size())
        {
            sleepMs(camera->config().camera.interCameraGapMs * waitScale);
        }
    }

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
    // 判定注入：每第 n 件强制 NG。
    // 两种场景共用：--flow-test（仿真产线）与 --stub（全桩模式）。
    // 生产运行恒为 0（不注入），由真实 AI 结果决定。
    const int ngEvery = simNgEvery_.load();
    if (ngEvery > 0)
    {
        const unsigned seq = inspectSeq_.fetch_add(1) + 1;
        if (seq % (unsigned)ngEvery == 0)
        {
            record.qualified   = false;
            record.defectCount = record.defectCount > 0 ? record.defectCount : 1;
            LOG_INFO("[判定注入] 第 %u 件强制判 NG（每 %d 件一次）", seq, ngEvery);
        }
    }

    record.finishedMs = nowMs();

    LOG_INFO("[检测] 3/5 汇总：%s 缺陷数=%d 机位=%u 用时=%llu ms",
             record.qualified ? "OK" : "NG", record.defectCount,
             (unsigned)record.items.size(),
             (unsigned long long)(record.finishedMs - record.startedMs));

    if (!repo_->save(record))
    {
        LOG_ERROR("[检测] 记录入库失败 id=%s（不影响本次判定）", record.id.c_str());
    }

    {
        std::lock_guard<std::mutex> lock(mutexLast_);
        last_ = record;
    }
    lastFinishMs_ = record.finishedMs;

    return record.qualified;
}

// ---------------------------------------------------------------- 设备辅助

ConveyorDevice* InspectionService::findConveyor()
{
    if (!conveyorId_.empty())
    {
        ConveyorDevice* preferred = ConveyorDevice::from(devices_.get(conveyorId_));
        if (preferred != nullptr)
        {
            return preferred;
        }
    }

    const std::vector<DeviceId> ids = devices_.ids();
    for (size_t i = 0; i < ids.size(); ++i)
    {
        ConveyorDevice* dev = ConveyorDevice::from(devices_.get(ids[i]));
        if (dev != nullptr)
        {
            return dev;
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

    if (!camera->writeCommand("CAPTURE"))
    {
        LOG_WARN("相机 %s 拍照指令下发失败", camera->id().c_str());
    }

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

        // 服务被要求停止时立刻返回，让流程尽快收尾（含停电机）
        if (!running_.load())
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

std::string InspectionService::nextFlowWorkpieceId()
{
    const unsigned seq = flowSeq_.fetch_add(1) + 1;
    char buf[64] = {0};
    ::snprintf(buf, sizeof(buf), "P%s%03u", nowStamp().c_str(), seq % 1000);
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
