#ifndef CHECK_DATA_DATABASE_STUB_INSPECTION_RECORD_REPOSITORY_H
#define CHECK_DATA_DATABASE_STUB_INSPECTION_RECORD_REPOSITORY_H

#include <deque>
#include <mutex>

#include "data_layer/database/inspection_record_repository.h"

namespace check
{

/*
    数据层 · 检测记录仓储（内存桩实现）

    存在的意义：
      真库（SQLite）还没接，但业务链路必须能跑通、界面必须能查到数据。
      本实现把记录放进内存队列（只保留最近 N 条），并打日志，
      这样"检测 → 入库 → 查询"三段链路从第一天就是连通的。

    替换方式：实现 InspectionRecordRepository 的 SqliteXxx 版本，
              在 data_layer 装配处换掉即可，业务层零改动。

    限制：进程重启即丢；只保留 keepRecent_ 条。
*/
class StubInspectionRecordRepository : public InspectionRecordRepository
{
public:
    explicit StubInspectionRecordRepository(size_t keepRecent = 200);

    bool   save(const InspectionRecord& record) override;
    bool   queryRecent(size_t limit, std::vector<InspectionRecord>& out) const override;
    bool   queryById(const std::string& id, InspectionRecord& out) const override;
    size_t count() const override;

private:
    mutable std::mutex    mutex_;
    std::deque<InspectionRecord> records_;
    size_t                keepRecent_;
};

} // namespace check

#endif // CHECK_DATA_DATABASE_STUB_INSPECTION_RECORD_REPOSITORY_H
