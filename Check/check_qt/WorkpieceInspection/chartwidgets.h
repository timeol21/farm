#ifndef CHARTWIDGETS_H
#define CHARTWIDGETS_H

#include <QWidget>
#include <QStringList>
#include <QVector>

// 帕累托图: 缺陷分类柱状 + 累计占比折线(纯 QPainter 绘制, 不依赖 QtCharts)
class BarChart : public QWidget
{
    Q_OBJECT

public:
    explicit BarChart(QWidget *parent = nullptr);
    void setData(const QVector<int> &counts, const QStringList &names);
    // 最小宽度 240: 三图并列在 1024×600(去侧边栏后约 860px)仍能放下
    QSize minimumSizeHint() const override { return QSize(240, 200); }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QVector<int> m_counts;
    QStringList m_names;
};

// 折线趋势图: 良率走势(纯 QPainter 绘制)
class TrendChart : public QWidget
{
    Q_OBJECT

public:
    explicit TrendChart(QWidget *parent = nullptr);
    // xLabels 非空时在图下方绘制 X 轴标签(自动抽稀, 最多显示 6 个)
    void setData(const QVector<double> &samples, double minV, double maxV,
                 const QString &unit, const QStringList &xLabels = QStringList());
    // 最小宽度 240: 同 BarChart, 保证 1024×600 三图并列不溢出
    QSize minimumSizeHint() const override { return QSize(240, 200); }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QVector<double> m_samples;
    double m_minV = 0.0;
    double m_maxV = 100.0;
    QString m_unit;
    QStringList m_xLabels;
};

#endif // CHARTWIDGETS_H
