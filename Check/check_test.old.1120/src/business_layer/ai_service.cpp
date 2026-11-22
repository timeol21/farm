#include "business_layer/ai_service.h"

#include "common/log/logger.h"

namespace check
{

AiService::DetectResult AiService::detect(const Frame& frame)
{
    // [STUB] 真实实现：把帧交给 RKNN 推理（当前走外部进程 / 后续改本进程内推理）
    DetectResult result;
    result.ok    = true;
    result.label = "UNKNOWN";
    result.score = 0.0f;
    result.count = 0;
    result.detail = "{\"stub\":true}";

    LOG_DEBUG("[STUB] AiService::detect frameBytes=%u", (unsigned)frame.data.size());
    return result;
}

} // namespace check
