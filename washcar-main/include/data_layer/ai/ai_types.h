#pragma once

#include <cstdint>
#include <string>
#include <vector>

// =============================================================================
// AI 检测结果的「持久化形状」(数据层)
//
// 为什么单独定义这两个结构, 而不直接用业务层的 DetectionResult:
//   DetectionResult 里混了三类东西 ——
//     · items       : 要落库的识别结果
//     · alarms      : 待报项, 纯运行时业务语义, 从不进库
//     · isValid()/hasItem() : 业务判定方法
//   数据层只需要第一类。让 DAO 直接吃 DetectionResult, 等于把业务枚举和告警语义
//   拖进数据层(原来 ai_dao.h 就 include 了 business_layer/detection/detection_object.h)。
//
// 字段与 ai_results 表严格对应, 不要在这里加"用不上但看着整齐"的字段:
//   camera_id / frame_timestamp / payload(JSON, 由 items 序列化而来)
//
// type 为什么是 int 而不是枚举:
//   库里 payload.type 一直存的就是 int(static_cast<int>(DetectionResultType))。
//   在这里引业务枚举, 等于把业务词汇塞回数据层。枚举与 int 的互转放在业务层做,
//   转换点只有一处(DetectionService::commitRound)。
// =============================================================================

namespace ai {

// 与 ai_results.payload 的一个数组元素一一对应
struct DetectionItemRecord {
    int         type = 0;              // 业务枚举的数值, 见 DetectionResultType
    bool        detected = false;
    std::string value;                 // 车牌号等文本结果
    float       confidence = 0.0f;
    int64_t     timestamp = 0;
    float       box[4] = {0, 0, 0, 0}; // 原图坐标 x1,y1,x2,y2
    std::string imagePath;             // 留证图片路径; 空 = 没留图
};

// 一次检测的持久化记录(ai_results 的一行)
struct DetectionResultRecord {
    std::string                      cameraId;
    int64_t                          frameTimestamp = 0;  // 帧采集时间(对应列 frame_timestamp)
    std::vector<DetectionItemRecord> items;               // 序列化进 payload 列
};

}  // namespace ai
