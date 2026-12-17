#ifndef REPORTGENERATOR_H
#define REPORTGENERATOR_H

#include <QString>
#include <QStringList>
#include <QList>
#include <QVector>
#include <QDate>
#include <QDateTime>

// 按日聚合的产量统计(周报/月报的最小数据单元)。
// 与 HourBucket 的区别: 小时桶只保留 24 个用于看板, 日桶保留 62 天用于月度报表。
struct DayStat {
    QString date;                 // yyyy-MM-dd
    int total = 0;
    int ok = 0;
    int ng = 0;
    QVector<int> defects;         // 长度 = defectCategoryCount(), 按缺陷类别计数

    double yieldPct() const { return total > 0 ? 100.0 * ok / total : 0.0; }
};

// 统计页图表用的时间片: 一个维度单元(小时/班次/周)的产出与缺陷分布。
// 与 DayStat 的区别: DayStat 是"按日持久化的原始数据", SeriesPoint 是
// "按任意口径聚合后的视图数据", 用完即弃, 不进磁盘。
struct SeriesPoint {
    QString label;
    int total = 0;
    int ok = 0;
    QVector<int> defects;

    double yieldPct() const { return total > 0 ? 100.0 * ok / total : 0.0; }
};

// 班次桶(最近 21 班): 统计页班次维度与交班报表共用的数据单元。
// 放在这里而不是 mainwindow.h——它属于"时间口径", 和 shiftKey 必须住在一起。
struct ShiftStat {
    qint64 key = 0;
    int total = 0;
    int ok = 0;
    QVector<int> defects;

    double yieldPct() const { return total > 0 ? 100.0 * ok / total : 0.0; }
};

namespace Report {

// 生成一个日区间报表(不写文件, 只产出结构化行), 便于 CSV / 界面 / 未来 MES 共用。
//   days        主窗口持有的日桶(可乱序, 内部按日期匹配)
//   endDate     区间最后一天(含)
//   dayCount    区间长度: 7=周报, 30=月报
//   title       报表标题(如「周报」)
//   camId       工位标识
//   daysWithData 输出参数: 区间内实际有产出的天数
// 返回 每行 = 每列的文本; 固定 dayCount 行明细, 无数据的日期补 0(形状稳定, 便于二次加工)。
QList<QStringList> buildPeriodReport(const QList<DayStat> &days,
                                     const QDate &endDate,
                                     int dayCount,
                                     const QString &title,
                                     const QString &camId,
                                     int *daysWithData = nullptr);

// 报表默认文件名: 例「周报_2026-10-25_2026-10-31.csv」
QString suggestedFileName(const QDate &endDate, int dayCount, bool withCsv = true);

// ================= 时间口径(只有这里定义, 别处一律复用) =================
// 三班制: 早班 08:00-16:00 / 中班 16:00-24:00 / 夜班 00:00-08:00。
// 夜班跨零点, 按工业惯例归入"开班那天"(即次日 0~8 点算前一天夜班),
// 这样班次 key 随真实时间严格递增, 趋势图不会出现时间轴错位。
// 需要两班制(12h)时只改本文件的 kShiftSeconds 与 shiftKey 的分段即可。
qint64 shiftKey(qint64 epochSecs);          // 班次唯一键(可比较大小)
QString shiftName(qint64 key);              // "早班" / "中班" / "夜班"
QString shiftLabel(qint64 key);             // 图表短标签, 例 "30早"

// 按 ISO 周(周一~周日)聚合最近 weeks 周, 最后一格为 endDate 所在周。
// 无数据的周 total=0, 由调用方决定是否跳过(统计页会跳过, 避免曲线掉到 0)。
QList<SeriesPoint> weeklySeries(const QList<DayStat> &days,
                                const QDate &endDate, int weeks);

// ================= 交班留档 =================
// 班次的起止时刻(夜班 key 的儒略日是开班日, 所以夜班起于当天 00:00)
QDateTime shiftBegin(qint64 key);
QDateTime shiftEnd(qint64 key);

// 单班报表: 班次/起止/产量/良率/缺陷分布/操作员, 交班时落一份到本地
QList<QStringList> buildShiftReport(const ShiftStat &s,
                                    const QString &camId,
                                    const QString &operatorId);

// 例 "shift_20261030_早班.csv"
QString shiftReportFileName(qint64 key);

} // namespace Report

#endif // REPORTGENERATOR_H
