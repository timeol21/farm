#ifndef CHECK_DATA_DATABASE_INSPECTION_RECORD_H
#define CHECK_DATA_DATABASE_INSPECTION_RECORD_H

#include <cstdint>
#include <string>
#include <vector>

namespace check
{

/*
    数据层 · 检测记录（持久化对象）

    一次"工件检测"对应一条主记录 + N 条机位明细：
      InspectionRecord
        ├─ 工件级结论（qualified / defectCount / 起止时间）
        └─ items[]：每个机位的识别结论与图片路径

    为什么图片只存路径不存内容：
      图片在 photo/result 与 photo/archive 里按小时分区落盘，
      数据库只记路径，回溯时按路径取图，避免库文件膨胀。
      图片被保留策略清掉时，记录仍在，界面上显示"图片已过期"。

    约束：本文件是纯数据模型，不含 SQL、不含文件读写。
*/
struct InspectionItem
{
    std::string cameraId;       // cam_front
    std::string cameraDir;      // front / back / left / right
    bool        qualified  = true;
    int         defectCount = 0;
    float       topScore    = 0.0f;
    std::string label;          // 主要缺陷类别（合格时为空）
    std::string resultImage;    // 画框结果图（photo/result/...）
    std::string archiveImage;   // 原图真实路径（photo/raw/...，后续搬到 archive）
    std::string resultText;     // 识别结果文本（photo/result_txt/...，暂存，未来由库表取代）
    std::string detail;         // AI 原始输出（JSON 字符串），排查用
};

struct InspectionRecord
{
    std::string id;             // 记录 id（工件流水号，缺省用时间戳生成）
    std::string boxId;          // 盒子编号，来自 system.json box.id
    std::string workpieceId;    // 工件编号（由上位机/PLC 提供，可空）
    std::string trigger;        // 触发来源：web / mqtt / plc / auto
    uint64_t    startedMs  = 0;
    uint64_t    finishedMs = 0;
    bool        qualified  = true;   // true = OK，false = NG
    int         defectCount = 0;

    std::vector<InspectionItem> items;

    // 序列化为 JSON（用于上报、界面展示、日志）
    std::string toJson() const;
};

} // namespace check

#endif // CHECK_DATA_DATABASE_INSPECTION_RECORD_H
