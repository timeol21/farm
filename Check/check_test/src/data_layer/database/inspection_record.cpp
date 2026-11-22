#include "data_layer/database/inspection_record.h"

#include "nlohmann/json.hpp"

namespace check
{

std::string InspectionRecord::toJson() const
{
    nlohmann::json root;
    root["id"]          = id;
    root["boxId"]       = boxId;
    root["workpieceId"] = workpieceId;
    root["trigger"]     = trigger;
    root["startedMs"]   = startedMs;
    root["finishedMs"]  = finishedMs;
    root["qualified"]   = qualified;
    root["defectCount"] = defectCount;

    nlohmann::json arr = nlohmann::json::array();
    for (size_t i = 0; i < items.size(); ++i)
    {
        const InspectionItem& it = items[i];
        nlohmann::json item;
        item["cameraId"]    = it.cameraId;
        item["cameraDir"]   = it.cameraDir;
        item["qualified"]   = it.qualified;
        item["defectCount"] = it.defectCount;
        item["topScore"]    = it.topScore;
        item["label"]       = it.label;
        item["resultImage"] = it.resultImage;
        item["archiveImage"] = it.archiveImage;
        item["resultText"]  = it.resultText;
        item["detail"]      = it.detail;
        arr.push_back(item);
    }
    root["items"] = arr;

    return root.dump();
}

} // namespace check
