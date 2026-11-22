#ifndef CHECK_DATA_DATABASE_INSPECTION_RECORD_REPOSITORY_H
#define CHECK_DATA_DATABASE_INSPECTION_RECORD_REPOSITORY_H

#include <cstddef>
#include <string>
#include <vector>

#include "data_layer/database/inspection_record.h"

namespace check
{

/*
    数据层 · 检测记录仓储（抽象接口）

    业务层只依赖本接口，不关心底下是 SQLite、MySQL 还是内存表。
    后续接真库时：写一个 SqliteInspectionRecordRepository 实现本接口，
    在数据层装配处替换掉桩实现即可，业务层代码不动。

    线程安全约定：实现方必须自行保证可被"检测线程写、界面线程读"并发调用。
*/
class InspectionRecordRepository
{
public:
    virtual ~InspectionRecordRepository() {}

    // 写入一条检测记录；失败返回 false（失败不应中断检测流程）
    virtual bool save(const InspectionRecord& record) = 0;

    // 查最近 limit 条，按时间倒序（界面列表用）
    virtual bool queryRecent(size_t limit, std::vector<InspectionRecord>& out) const = 0;

    // 按 id 查单条（界面详情用）
    virtual bool queryById(const std::string& id, InspectionRecord& out) const = 0;

    // 统计总数（分页/概览用）
    virtual size_t count() const = 0;
};

} // namespace check

#endif // CHECK_DATA_DATABASE_INSPECTION_RECORD_REPOSITORY_H
