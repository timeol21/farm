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
        int         defectCount = 0; // 客户图判定为“有缺陷”的框数（含区域 ROI 规则）
        std::string detail;       // 原始结果（JSON 字符串）
        std::string resultImage;  // 画框结果图（类别名 + 置信度），失败为空
        std::string resultDefect; // 缺陷标注图（统一写"有缺陷"，无类别/置信度），失败为空
        std::string resultText;   // 识别结果文本绝对路径（失败或关闭时为空）
    };

    AiService() = default;

    DetectResult detect(const Frame& frame);

    /*
        批量并行识别入口：runtimeDir 为该 worker 独占的临时工作目录。
        推理 demo 会把 out.png / out_defect.png 写到 cwd，多 worker 不能共用同一 cwd；
        slot 用于区分临时策略文件名（/tmp/check_policy_<pid>_w<slot>.json）。
        与 detect() 共用同一套识别/归档逻辑，只是不做全局串行加锁。
    */
    DetectResult detectInDir(const Frame& frame,
                             const std::string& runtimeDir,
                             int slot);

    bool         ready();

private:
    bool        checkEngine();
    /*
        detect / detectInDir 的统一实现：runtimeDir 为空表示单帧串行（持 g_inferMutex、
        cwd=workDir_）；非空表示批量 worker 专用隔离目录（无全局锁、cwd=runtimeDir）。
    */
    DetectResult detectImpl(const Frame& frame,
                            const std::string& runtimeDir,
                            int slot);
    std::string writeTempImage(const Frame& frame) const;
    /*
        把推理程序产出的结果图归档到指定目录，保持"与原图同名、按相机/小时分区"。
        dirKey/dirDefault 用来区分两种产物：
          io.result_dir        → photo/result          类别名 + 置信度（原有）
          io.result_defect_dir → photo/result_defect   统一"有缺陷"（新增，给客户看）
    */
    std::string archiveResultImage(const std::string& sourceImage,
                                   const std::string& inputImage,
                                   const std::string& dirKey,
                                   const std::string& dirDefault) const;

    /*
        把识别结果写成文本（暂存手段，将来换数据库时替换本方法即可）。
        每行前缀是"图片文件名里的时间点"，与日志行格式一致，便于按时间对账。
        落盘位置：<io.result_txt_dir>/<相机>/<小时>/<与原图同名>.txt
    */
    std::string writeResultText(const std::string& inputImage,
                                const DetectResult& result,
                                long long costMs) const;

    /*
        推理通道解析结果（绝对路径）。
        配置里的相对路径一律按项目根换算，所以整个项目改名/搬到别处不用改配置。
        若配置指向的目录被改名（例如 third_party/rknn_model_zoo 被改成别的名字），
        checkEngine() 会按可执行文件名在 third_party 的各子目录下自动找回来，
        并把实际使用的路径记在这三个成员里，命令拼接也只认它们。
    */
    std::string workDir_;
    std::string exePath_;
    std::string modelPath_;

    bool ready_ = false;
};

} // namespace check

#endif // CHECK_BUSINESS_AI_SERVICE_H
