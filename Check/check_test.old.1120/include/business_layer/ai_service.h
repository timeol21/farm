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

    当前阶段：外部推理通道（与既有 yolov5 工程约定一致）暂不接入，
              先返回桩结果，保证业务链路可跑通。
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
        std::string detail;     // 原始结果（JSON 字符串）
    };

    AiService() = default;

    DetectResult detect(const Frame& frame);
    bool         ready() const { return ready_; }

private:
    bool ready_ = false;        // [STUB] 模型加载后置 true
};

} // namespace check

#endif // CHECK_BUSINESS_AI_SERVICE_H
