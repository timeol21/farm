#ifndef CHECK_BUSINESS_CAPTURE_SERVICE_H
#define CHECK_BUSINESS_CAPTURE_SERVICE_H

#include <string>
#include <vector>

#include "business_layer/ai_service.h"
#include "common/types.h"

namespace check
{

class DeviceBase;
class DeviceManager;

/*
    业务层 · 单次拍照识别服务（无业务流程）

    职责边界：
      - 只做一件事：选一台相机 → 让它拍一张 → 拿帧 → 交给 AiService 识别 → 汇总结果。
      - 不碰传输带、不碰探头、不做合格/不合格判定、不入库。
      - 照片与识别结果的落盘由下层完成（相机驱动存原图、AiService 存结果图与 txt），
        本类只负责调用与汇总，不自己拼路径。

    调用链（严格自上而下，业务层只依赖数据层的接口）：
        CaptureService::captureOnce()
            └─ DeviceBase::writeCommand("CAPTURE")   ← 数据层：相机驱动完成拍照并发布帧
            └─ DeviceManager::frameBuffer().get()    ← 数据层：取回刚发布的帧
            └─ AiService::detect(frame)              ← 业务层内的识别服务

    用途：接一台相机后的最小验证路径（--capture），也可作为后续流程的最小单元。
*/
class CaptureService
{
public:
    struct Result
    {
        bool        ok = false;         // 拍照成功且识别成功
        std::string cameraId;           // 实际使用的相机 id
        std::string imagePath;          // 原图绝对路径（photo/raw/...）
        std::string resultImage;        // 画框结果图绝对路径（photo/result/...）
        std::string resultDefect;       // 缺陷标注图绝对路径（photo/result_defect/...）
        std::string resultText;         // 识别结果文本绝对路径（photo/result_txt/...）
        std::string label;              // 最高置信度类别
        float       score = 0.0f;       // 最高置信度
        int         count = 0;          // 检出目标数
        long long   costMs = 0;         // 识别耗时
        std::string error;              // 失败原因（ok=false 时非空）
    };

    CaptureService(DeviceManager& devices, AiService& ai);

    // 所有可用（enabled 且为串口相机）的相机 id
    std::vector<std::string> cameraIds() const;

    /*
        拍一张并识别。
        cameraId 传空 = 用第一台可用相机（--capture 的默认行为）。
        frameTimeoutMs 是等待帧发布的上限；真实驱动是同步写帧，通常几毫秒就能取到。
    */
    Result captureOnce(const std::string& cameraId, int frameTimeoutMs = 3000);

private:
    DeviceBase* findCamera(const std::string& preferId) const;
    bool        waitFrame(DeviceBase* camera, int timeoutMs, Frame& frame) const;

    DeviceManager& devices_;
    AiService&     ai_;
};

} // namespace check

#endif // CHECK_BUSINESS_CAPTURE_SERVICE_H
