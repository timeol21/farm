#include "data_layer/database/stub_inspection_record_repository.h"

#include "common/log/logger.h"

namespace check
{

StubInspectionRecordRepository::StubInspectionRecordRepository(size_t keepRecent)
    : keepRecent_(keepRecent == 0 ? 1 : keepRecent)
{
}

bool StubInspectionRecordRepository::save(const InspectionRecord& record)
{
    std::lock_guard<std::mutex> lock(mutex_);

    // [STUB] 真实实现：INSERT INTO inspection_record / inspection_item
    records_.push_back(record);
    while (records_.size() > keepRecent_)
    {
        records_.pop_front();
    }

    LOG_INFO("[STUB] 检测记录已入库 id=%s qualified=%d 机位=%u 缺陷数=%d（内存，未落盘）",
             record.id.c_str(), (int)record.qualified,
             (unsigned)record.items.size(), record.defectCount);
    return true;
}

bool StubInspectionRecordRepository::queryRecent(size_t limit,
                                                 std::vector<InspectionRecord>& out) const
{
    std::lock_guard<std::mutex> lock(mutex_);

    out.clear();
    if (limit == 0 || limit > records_.size())
    {
        limit = records_.size();
    }

    // 倒序：最新的在前
    for (size_t i = 0; i < limit; ++i)
    {
        out.push_back(records_[records_.size() - 1 - i]);
    }
    return true;
}

bool StubInspectionRecordRepository::queryById(const std::string& id,
                                               InspectionRecord& out) const
{
    std::lock_guard<std::mutex> lock(mutex_);

    for (size_t i = 0; i < records_.size(); ++i)
    {
        if (records_[i].id == id)
        {
            out = records_[i];
            return true;
        }
    }
    return false;
}

size_t StubInspectionRecordRepository::count() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return records_.size();
}

} // namespace check
