#include "reportgenerator.h"
#include "partdata.h"

#include <QDateTime>
#include <QObject>
#include <QtMath>

namespace {

QString pct(double v)
{
    return QString::number(v, 'f', 1);
}

} // namespace

QList<QStringList> Report::buildPeriodReport(const QList<DayStat> &days,
                                             const QDate &endDate,
                                             int dayCount,
                                             const QString &title,
                                             const QString &camId,
                                             int *daysWithData)
{
    if (daysWithData)
        *daysWithData = 0;
    if (dayCount <= 0)
        dayCount = 7;

    const QDate start = endDate.addDays(-(dayCount - 1));
    const QString startStr = start.toString(QStringLiteral("yyyy-MM-dd"));
    const QString endStr = endDate.toString(QStringLiteral("yyyy-MM-dd"));

    // —— 区间内按日取值(无记录补 0, 保证报表形状固定) ——
    QVector<DayStat> rows;
    rows.reserve(dayCount);
    int total = 0, ok = 0, ng = 0, withData = 0;
    QVector<int> defectSum;
    defectSum.fill(0, defectCategoryCount());
    int bestIdx = -1, worstIdx = -1;

    for (int i = 0; i < dayCount; ++i) {
        const QString d = start.addDays(i).toString(QStringLiteral("yyyy-MM-dd"));
        DayStat cur;
        cur.date = d;
        cur.defects.fill(0, defectCategoryCount());

        for (int k = 0; k < days.size(); ++k) {
            if (days.at(k).date != d)
                continue;
            cur = days.at(k);
            if (cur.defects.size() < defectCategoryCount())
                cur.defects.resize(defectCategoryCount());
            break;
        }

        if (cur.total > 0) {
            ++withData;
            if (bestIdx < 0 || cur.yieldPct() > rows.at(bestIdx).yieldPct())
                bestIdx = rows.size();
            if (worstIdx < 0 || cur.yieldPct() < rows.at(worstIdx).yieldPct())
                worstIdx = rows.size();
        }

        total += cur.total;
        ok += cur.ok;
        ng += cur.ng;
        for (int k = 0; k < defectSum.size() && k < cur.defects.size(); ++k)
            defectSum[k] += cur.defects.at(k);

        rows.append(cur);
    }

    if (daysWithData)
        *daysWithData = withData;

    // —— 汇总指标 ——
    const double yieldAll = total > 0 ? 100.0 * ok / total : 0.0;
    int mainDefect = -1, mainCnt = 0;
    for (int i = 0; i < defectSum.size(); ++i) {
        if (defectSum.at(i) > mainCnt) {
            mainCnt = defectSum.at(i);
            mainDefect = i;
        }
    }

    QList<QStringList> out;
    out << (QStringList() << QObject::tr("=== %1  %2 ~ %3 ===").arg(title, startStr, endStr));
    out << (QStringList() << QObject::tr("生成时间")
                          << QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
    out << (QStringList() << QObject::tr("产线工位") << camId);
    out << (QStringList() << QObject::tr("统计区间")
                          << QObject::tr("%1 ~ %2 (%3 天)").arg(startStr, endStr).arg(dayCount));
    out << (QStringList() << QObject::tr("有效生产天数") << QObject::tr("%1 天").arg(withData));
    out << (QStringList() << QObject::tr("检测总数") << QString::number(total));
    out << (QStringList() << QObject::tr("OK") << QString::number(ok));
    out << (QStringList() << QObject::tr("NG") << QString::number(ng));
    out << (QStringList() << QObject::tr("区间良率") << pct(yieldAll) + QStringLiteral("%"));
    out << (QStringList() << QObject::tr("日均产量")
                          << QString::number(withData > 0 ? double(total) / withData : 0.0, 'f', 0));

    if (bestIdx >= 0)
        out << (QStringList() << QObject::tr("最好日")
                              << QStringLiteral("%1  良率 %2%  检测 %3 件")
                                     .arg(rows.at(bestIdx).date,
                                          pct(rows.at(bestIdx).yieldPct()))
                                     .arg(rows.at(bestIdx).total));
    if (worstIdx >= 0)
        out << (QStringList() << QObject::tr("最差日")
                              << QStringLiteral("%1  良率 %2%  检测 %3 件")
                                     .arg(rows.at(worstIdx).date,
                                          pct(rows.at(worstIdx).yieldPct()))
                                     .arg(rows.at(worstIdx).total));
    if (mainDefect >= 0 && mainCnt > 0)
        out << (QStringList() << QObject::tr("主要缺陷")
                              << QStringLiteral("%1  %2 次  占 NG 的 %3%")
                                     .arg(defectCategoryName(mainDefect))
                                     .arg(mainCnt)
                                     .arg(pct(ng > 0 ? 100.0 * mainCnt / ng : 0.0)));
    else
        out << (QStringList() << QObject::tr("主要缺陷") << QObject::tr("无"));

    // —— 逐日明细表 ——
    out << QStringList();
    QStringList header;
    header << QObject::tr("日期") << QObject::tr("检测数") << QObject::tr("OK")
           << QObject::tr("NG") << QObject::tr("良率%");
    for (int i = 0; i < defectCategoryCount(); ++i)
        header << defectCategoryName(i);
    out << header;

    for (int i = 0; i < rows.size(); ++i) {
        const DayStat &d = rows.at(i);
        QStringList line;
        line << d.date
             << QString::number(d.total)
             << QString::number(d.ok)
             << QString::number(d.ng)
             << (d.total > 0 ? pct(d.yieldPct()) : QString());
        for (int k = 0; k < defectCategoryCount(); ++k)
            line << QString::number(k < d.defects.size() ? d.defects.at(k) : 0);
        out << line;
    }

    // —— 合计行 ——
    QStringList sum;
    sum << QObject::tr("合计")
        << QString::number(total)
        << QString::number(ok)
        << QString::number(ng)
        << (total > 0 ? pct(yieldAll) : QString());
    for (int k = 0; k < defectCategoryCount(); ++k)
        sum << QString::number(defectSum.value(k));
    out << sum;

    return out;
}

QString Report::suggestedFileName(const QDate &endDate, int dayCount, bool withCsv)
{
    if (dayCount <= 0)
        dayCount = 7;
    const QDate start = endDate.addDays(-(dayCount - 1));
    const QString tag = (dayCount == 7) ? QObject::tr("周报") : QObject::tr("月报");
    QString name = QStringLiteral("%1_%2_%3")
            .arg(tag, start.toString(QStringLiteral("yyyyMMdd")),
                 endDate.toString(QStringLiteral("yyyyMMdd")));
    if (withCsv)
        name += QStringLiteral(".csv");
    return name;
}

// ================= 班次口径 =================
// 三班制: 早 08:00-16:00 / 中 16:00-24:00 / 夜 00:00-08:00(归前一天)。
// 若现场是两班制(12 小时), 把 kShiftCount 改为 2 并调整下面两处时分界即可。
namespace {
const int kShiftStartHour = 8;    // 早班开班时刻
const int kShiftHours     = 8;    // 每班时长
const int kShiftCount     = 3;    // 每天班次数
}

qint64 Report::shiftKey(qint64 epochSecs)
{
    const QDateTime dt = QDateTime::fromSecsSinceEpoch(epochSecs);
    const QDate d = dt.date();
    const int h = dt.time().hour();
    if (h >= kShiftStartHour && h < kShiftStartHour + kShiftHours)
        return d.toJulianDay() * kShiftCount + 0;             // 早班
    if (h >= kShiftStartHour + kShiftHours)
        return d.toJulianDay() * kShiftCount + 1;             // 中班
    return d.addDays(-1).toJulianDay() * kShiftCount + 2;     // 夜班: 0~8 点算前一天
}

QString Report::shiftName(qint64 key)
{
    const int no = int(key % kShiftCount);
    switch (no) {
    case 0:  return QObject::tr("早班");
    case 1:  return QObject::tr("中班");
    default: return QObject::tr("夜班");
    }
}

QString Report::shiftLabel(qint64 key)
{
    const QDate d = QDate::fromJulianDay(key / kShiftCount);
    static const char *const kTag[] = { "早", "中", "夜" };
    const int no = qBound(0, int(key % kShiftCount), kShiftCount - 1);
    return QStringLiteral("%1%2").arg(d.day()).arg(QString::fromUtf8(kTag[no]));
}

QList<SeriesPoint> Report::weeklySeries(const QList<DayStat> &days,
                                        const QDate &endDate, int weeks)
{
    QList<SeriesPoint> out;
    if (weeks <= 0)
        weeks = 8;

    // endDate 所在 ISO 周的周一
    const QDate monday = endDate.addDays(1 - endDate.dayOfWeek());

    for (int i = weeks - 1; i >= 0; --i) {
        const QDate start = monday.addDays(-7 * i);
        const QDate stop  = start.addDays(6);

        SeriesPoint pt;
        pt.label = QStringLiteral("W%1").arg(start.weekNumber());
        pt.defects.fill(0, defectCategoryCount());

        for (int k = 0; k < days.size(); ++k) {
            const DayStat &d = days.at(k);
            const QDate dd = QDate::fromString(d.date, QStringLiteral("yyyy-MM-dd"));
            if (!dd.isValid() || dd < start || dd > stop)
                continue;
            pt.total += d.total;
            pt.ok += d.ok;
            for (int c = 0; c < pt.defects.size() && c < d.defects.size(); ++c)
                pt.defects[c] += d.defects.at(c);
        }
        out << pt;
    }
    return out;
}

// ================= 交班留档 =================

QDateTime Report::shiftBegin(qint64 key)
{
    const QDate d = QDate::fromJulianDay(key / kShiftCount);
    const int no = int(key % kShiftCount);
    const QTime t = (no == 0) ? QTime(8, 0)
                  : (no == 1) ? QTime(16, 0)
                              : QTime(0, 0);
    return QDateTime(d, t);
}

QDateTime Report::shiftEnd(qint64 key)
{
    return shiftBegin(key).addSecs(kShiftHours * 3600);
}

QList<QStringList> Report::buildShiftReport(const ShiftStat &s,
                                            const QString &camId,
                                            const QString &operatorId)
{
    const QDateTime b = shiftBegin(s.key);
    const QDateTime e = shiftEnd(s.key);
    const int ng = s.total - s.ok;

    QList<QStringList> out;
    out << (QStringList() << QObject::tr("=== 班次交接报表 ==="));
    out << (QStringList() << QObject::tr("班次")
                          << QStringLiteral("%1  %2")
                                 .arg(b.date().toString(QStringLiteral("yyyy-MM-dd")),
                                      shiftName(s.key)));
    out << (QStringList() << QObject::tr("起止时间")
                          << QStringLiteral("%1 ~ %2")
                                 .arg(b.toString(QStringLiteral("MM-dd HH:mm")),
                                      e.toString(QStringLiteral("MM-dd HH:mm"))));
    out << (QStringList() << QObject::tr("产线工位") << camId);
    out << (QStringList() << QObject::tr("操作员")
                          << (operatorId.isEmpty() ? QObject::tr("(未登记)") : operatorId));
    out << (QStringList() << QObject::tr("生成时间")
                          << QDateTime::currentDateTime()
                                 .toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
    out << QStringList();
    out << (QStringList() << QObject::tr("检测总数") << QString::number(s.total));
    out << (QStringList() << QObject::tr("OK") << QString::number(s.ok));
    out << (QStringList() << QObject::tr("NG") << QString::number(ng));
    out << (QStringList() << QObject::tr("班次良率")
                          << QString::number(s.yieldPct(), 'f', 1) + QStringLiteral("%"));
    out << QStringList();
    out << (QStringList() << QObject::tr("缺陷类型") << QObject::tr("数量")
                          << QObject::tr("占本班 NG"));
    for (int i = 0; i < defectCategoryCount(); ++i) {
        const int c = (i < s.defects.size()) ? s.defects.at(i) : 0;
        QStringList row;
        row << defectCategoryName(i) << QString::number(c);
        row << (ng > 0 ? QString::number(100.0 * c / ng, 'f', 1) + QStringLiteral("%")
                       : QStringLiteral("—"));
        out << row;
    }
    return out;
}

QString Report::shiftReportFileName(qint64 key)
{
    const QDate d = QDate::fromJulianDay(key / kShiftCount);
    return QStringLiteral("shift_%1_%2.csv")
            .arg(d.toString(QStringLiteral("yyyyMMdd")), shiftName(key));
}
