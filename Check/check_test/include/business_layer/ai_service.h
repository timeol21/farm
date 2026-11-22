#ifndef CHECK_BUSINESS_AI_SERVICE_H
#define CHECK_BUSINESS_AI_SERVICE_H

#include <string>

#include "common/types.h"

namespace check
{

/*
    业务层 · AI 服务
    提供两类能力：图像识别推理、深度学习数据处理。
    由业务场景按需调用。

    === 当前实现：外部进程推理（rknn_yolov5_demo）===
    与既有 yolov5 工程约定一致：
        cd <engine.work_dir>
        LD_LIBRARY_PATH=./lib ./rknn_yolov5_demo <model.rknn> <图片绝对路径>
    程序在 cwd 下产出 out.png（画好框的结果图），并在 stdout 逐行打印：
        <label> @ (x1 y1 x2 y2) <conf>
    本服务负责：调起进程、解析这些行、把 out.png 归档到 photo/result/<相机>/<小时>/。

    === 为什么用外部进程而不是链进 librknnrt ===
    现有模型转换与后处理都在 rknn_model_zoo 工程里，链进来要连带 librga、OpenCV，
    第一次接入先保证"能跑通、能验图"；后续要提性能再改成进程内推理，
    只需替换 detect() 内部实现，业务层与检测流程完全不动。

    === 失败策略 ===
    推理失败（程序缺失 / 超时 / 无输出）一律返回 ok=false，
    由 InspectionService 按"不敢放行"处理为 NG，绝不当合格品放过去。
*/
class AiService
{
public:
    struct DetectResult
    {
        bool        ok = false;
        std::string label;
        float       score = 0.0f;
        int         count = 0;
        std::string detail;       // 原始结果（JSON 字符串）
        std::string resultImage;  // 画框结果图绝对路径（失败为空）
        std::string resultText;   // 识别结果文本绝对路径（失败或关闭时为空）
    };

    AiService() = default;

    DetectResult detect(const Frame& frame);
    bool         ready();

private:
    bool        checkEngine();
    std::string writeTempImage(const Frame& frame) const;
    std::string archiveResultImage(const std::string& sourcePng,
                                   const std::string& inputImage) const;

    /*
        把识别结果写成文本（暂存手段，将来换数据库时替换本方法即可）。
        每行前缀是"图片文件名里的时间点"，与日志行格式一致，便于按时间对账。
        落盘位置：<io.result_txt_dir>/<相机>/<小时>/<与原图同名>.txt
    */
    std::string writeResultText(const std::string& inputImage,
                                const DetectResult& result,
                                long long costMs) const;

    bool ready_ = false;
};

} // namespace check

#endif // CHECK_BUSINESS_AI_SERVICE_H
