#ifndef STATSPAGE_H
#define STATSPAGE_H

#include <QWidget>
#include <QVector>
#include <QStringList>

class BarChart;
class TrendChart;
class QGroupBox;
class QLabel;
class QPushButton;
class QTableWidget;

// 统计页的一次性快照: 由主窗口按"当前维度"聚合后整体下发。
// 页面自身不做任何时间口径计算——口径只在 reportgenerator 里定义一处,
// 否则"页面显示的最差班次"和"导出的周报"迟早会算出两个数。
struct StatsData {
    int total = 0;
    int ok = 0;
    int ng = 0;
    QVector<int> defectCounts;     // 全期缺陷计数(摘要兜底)
    QVector<double> yieldTrend;    // 最近 120 件累计良率(零件级, 与维度无关)
    QVector<double> seriesYield;   // 当前维度各时段良率
    QStringList seriesLabels;
    QVector<int> seriesDefects;    // 当前维度区间内的缺陷分布
};

// 统计分析页: 维度切换(小时/班次/周) + 趋势 + 帕累托 + 明细 + 摘要 + 报表导出
class StatsPage : public QWidget
{
    Q_OBJECT

public:
    enum Dimension {
        DimHour  = 0,   // 最近 24 小时
        DimShift = 1,   // 最近 21 班(7 天 × 3 班)
        DimWeek  = 2    // 最近 8 周
    };

    explicit StatsPage(QWidget *parent = nullptr);

    Dimension dimension() const { return m_dim; }
    void refresh(const StatsData &data);

signals:
    void dimensionChanged(int dim);      // 主窗口据此重算并回灌 refresh()
    void weekReportRequested();          // 周报导出
    void monthReportRequested();         // 月报导出

private:
    void buildUi();
    void updateDimensionUi();
    void setDimension(Dimension dim);

    TrendChart *m_trend = nullptr;       // 零件级良率趋势
    TrendChart *m_dimTrend = nullptr;    // 维度级良率趋势
    BarChart *m_pareto = nullptr;
    QTableWidget *m_classTable = nullptr;
    QLabel *m_lblSummary = nullptr;
    QGroupBox *m_gbDim = nullptr;
    QPushButton *m_dimBtns[3] = { nullptr, nullptr, nullptr };

    Dimension m_dim = DimHour;
    StatsData m_last;
};

#endif // STATSPAGE_H
