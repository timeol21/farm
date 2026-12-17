#include "business_layer/capture_service.h"

#include <chrono>
#include <thread>

#include "common/log/logger.h"
#include "data_layer/device/device_base.h"
#include "data_layer/device/device_manager.h"

namespace check
{

namespace
{
long long elapsedMs(std::chrono::steady_clock::time_point since)
{
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(now - since).count();
}
} // namespace

CaptureService::CaptureService(DeviceManager& devices, AiService& ai)
    : devices_(devices)
    , ai_(ai)
{
}

std::vector<std::string> CaptureService::cameraIds() const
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
        if (dev->type() != DeviceType::SERIAL_CAMERA || !dev->config().enabled)
        {
            continue;
        }
        out.push_back(ids[i]);
    }
    return out;
}

DeviceBase* CaptureService::findCamera(const std::string& preferId) const
{
    const std::vector<DeviceId> ids = devices_.ids();

    if (!preferId.empty())
    {
        DeviceBase* dev = devices_.get(preferId);
        if (dev != nullptr && dev->type() == DeviceType::SERIAL_CAMERA &&
            dev->config().enabled)
        {
            return dev;
        }
        LOG_WARN("[拍照] 指定的相机 %s 不可用，自动改用第一台可用相机", preferId.c_str());
    }

    for (size_t i = 0; i < ids.size(); ++i)
    {
        DeviceBase* dev = devices_.get(ids[i]);
        if (dev != nullptr && dev->type() == DeviceType::SERIAL_CAMERA &&
            dev->config().enabled)
        {
            return dev;
        }
    }
    return nullptr;
}

bool CaptureService::waitFrame(DeviceBase* camera, int timeoutMs, Frame& frame) const
{
    const int stepMs = 20;
    int waited = 0;

    while (waited <= timeoutMs)
    {
        if (devices_.frameBuffer().get(camera->id(), frame) && !frame.data.empty())
        {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));
        waited += stepMs;
    }
    return false;
}

CaptureService::Result CaptureService::captureOnce(const std::string& cameraId,
                                                   int frameTimeoutMs)
{
    Result result;
    result.cameraId = cameraId;

    DeviceBase* camera = findCamera(cameraId);
    if (camera == nullptr)
    {
        result.error = "没有可用的串口相机（检查 devices.json 中 type=SERIAL_CAMERA 且 enabled=true）";
        LOG_ERROR("[拍照] %s", result.error.c_str());
        return result;
    }
    result.cameraId = camera->id();

    // 1) 下发拍照：真实驱动在这里完成"发命令 → 收图 → 落盘 → 发布帧"，是同步的
    LOG_INFO("[拍照] %s 开始拍照（%s）", camera->id().c_str(),
             camera->config().serial.device.c_str());

    const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    if (!camera->writeCommand("CAPTURE"))
    {
        result.error = "拍照失败（检查相机是否插好、串口是否被占用）";
        LOG_ERROR("[拍照] %s %s", camera->id().c_str(), result.error.c_str());
        return result;
    }

    // 2) 取帧（驱动已把帧写进 FrameBuffer，这里通常一次就能命中）
    Frame frame;
    if (!waitFrame(camera, frameTimeoutMs, frame))
    {
        result.error = "拍照指令成功但没有取到图像帧";
        LOG_ERROR("[拍照] %s %s", camera->id().c_str(), result.error.c_str());
        return result;
    }

    result.imagePath = frame.sourcePath;
    LOG_INFO("[拍照] %s 完成：%s（%dx%d，%u 字节，用时 %lldms）",
             camera->id().c_str(),
             result.imagePath.empty() ? "-" : result.imagePath.c_str(),
             frame.width, frame.height, (unsigned)frame.data.size(), elapsedMs(t0));

    // 3) 交给 AI 识别（结果图与 txt 由 AiService 落盘）
    const AiService::DetectResult det = ai_.detect(frame);

    result.resultImage  = det.resultImage;
    result.resultDefect = det.resultDefect;
    result.resultText  = det.resultText;
    result.label       = det.label;
    result.score       = det.score;
    result.count       = det.count;
    result.costMs      = elapsedMs(t0);

    if (!det.ok)
    {
        result.error = "识别失败（原图已保存，可先人工看这张图）";
        LOG_ERROR("[拍照] %s %s", camera->id().c_str(), result.error.c_str());
        return result;
    }

    result.ok = true;
    LOG_INFO("[拍照] %s 识别完成：%d 个目标 最高=%s(%.2f) 用时=%lldms",
             camera->id().c_str(), det.count,
             det.label.empty() ? "NONE" : det.label.c_str(), det.score, result.costMs);
    LOG_INFO("[拍照] 原图=%s", result.imagePath.empty() ? "-" : result.imagePath.c_str());
    LOG_INFO("[拍照] 结果图=%s", result.resultImage.empty() ? "-" : result.resultImage.c_str());
    LOG_INFO("[拍照] 缺陷图=%s", result.resultDefect.empty() ? "-" : result.resultDefect.c_str());
    LOG_INFO("[拍照] 结果文本=%s", result.resultText.empty() ? "-" : result.resultText.c_str());

    return result;
}

} // namespace check
