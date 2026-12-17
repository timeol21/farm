#include "chartwidgets.h"

#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QFontMetrics>
#include <QtMath>

// ============================ BarChart(帕累托) ============================

BarChart::BarChart(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(280, 200);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAttribute(Qt::WA_OpaquePaintEvent, true);   // 每帧填满矩形, 省背景擦除
}

void BarChart::setData(const QVector<int> &counts, const QStringList &names)
{
    m_counts = counts;
    m_names = names;
    update();
}

void BarChart::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), QColor(13, 18, 28));

    const int n = m_counts.size();
    if (n == 0 || m_names.size() != n) {
        p.setPen(QColor(120, 136, 158));
        p.drawText(rect(), Qt::AlignCenter, tr("暂无数据"));
        return;
    }

    qint64 total = 0;
    int maxC = 1;
    for (int i = 0; i < n; ++i) {
        total += m_counts.at(i);
        if (m_counts.at(i) > maxC)
            maxC = m_counts.at(i);
    }

    // 图表区域(留出左轴/右轴/上下边距)
    const int ml = 38, mr = 42, mt = 24, mb = 30;
    const QRectF ch(ml, mt, width() - ml - mr, height() - mt - mb);
    if (ch.width() < 40 || ch.height() < 40)
        return;

    QFont f = p.font();
    f.setPointSize(8);
    p.setFont(f);

    // 横向网格 + 左轴刻度(数量)
    const int gridN = 4;
    for (int i = 0; i <= gridN; ++i) {
        const qreal yy = ch.bottom() - ch.height() * i / gridN;
        p.setPen(QPen(QColor(30, 40, 56), 1));
        p.drawLine(QPointF(ch.left(), yy), QPointF(ch.right(), yy));
        p.setPen(QColor(122, 138, 160));
        p.drawText(QRectF(0, yy - 8, ml - 6, 16), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(maxC * i / gridN));
    }

    // 柱 + 分类名 + 数量 + 累计占比点
    const qreal bw = ch.width() / n;
    QVector<QPointF> cum;
    qint64 acc = 0;
    for (int i = 0; i < n; ++i) {
        acc += m_counts.at(i);

        const qreal bh = ch.height() * m_counts.at(i) / maxC;
        const QRectF bar(ch.left() + i * bw + bw * 0.18, ch.bottom() - bh, bw * 0.64, bh);
        QLinearGradient g(bar.topLeft(), bar.bottomLeft());
        g.setColorAt(0.0, QColor(64, 148, 255));
        g.setColorAt(1.0, QColor(30, 84, 168));
        p.fillRect(bar, g);
        p.setPen(QPen(QColor(96, 166, 255), 1));
        p.drawRect(bar);

        if (m_counts.at(i) > 0) {
            p.setPen(QColor(202, 216, 236));
            p.drawText(QRectF(bar.left() - 12, bar.top() - 16, bar.width() + 24, 15),
                       Qt::AlignHCenter, QString::number(m_counts.at(i)));
        }
        p.setPen(QColor(150, 166, 188));
        p.drawText(QRectF(ch.left() + i * bw, ch.bottom() + 6, bw, 16),
                   Qt::AlignHCenter, m_names.at(i));

        const qreal pct = total > 0 ? 100.0 * acc / total : 0.0;
        cum << QPointF(ch.left() + i * bw + bw / 2,
                       ch.bottom() - ch.height() * pct / 100.0);
    }

    // 右轴刻度(累计 0/50/100%)
    for (int i = 0; i <= 2; ++i) {
        const qreal pct = 50.0 * i;
        const qreal yy = ch.bottom() - ch.height() * pct / 100.0;
        p.setPen(QColor(122, 138, 160));
        p.drawText(QRectF(ch.right() + 6, yy - 8, mr - 8, 16),
                   Qt::AlignLeft | Qt::AlignVCenter, QString::number(int(pct)) + "%");
    }

    // 累计占比折线
    if (n > 1) {
        p.setPen(QPen(QColor(255, 178, 84), 2));
        p.setBrush(QColor(255, 178, 84));
        for (int i = 0; i < cum.size(); ++i) {
            if (i > 0)
                p.drawLine(cum.at(i - 1), cum.at(i));
            p.drawEllipse(cum.at(i), 2.5, 2.5);
        }
    }
}

// ============================ TrendChart(趋势) ============================

TrendChart::TrendChart(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(280, 200);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAttribute(Qt::WA_OpaquePaintEvent, true);   // 每帧填满矩形, 省背景擦除
}

void TrendChart::setData(const QVector<double> &samples, double minV, double maxV,
                         const QString &unit, const QStringList &xLabels)
{
    m_samples = samples;
    m_minV = minV;
    m_maxV = maxV;
    m_unit = unit;
    m_xLabels = xLabels;
    update();
}

void TrendChart::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), QColor(13, 18, 28));

    if (m_samples.size() < 2) {
        p.setPen(QColor(120, 136, 158));
        p.drawText(rect(), Qt::AlignCenter,
                   m_samples.isEmpty() ? tr("暂无数据") : tr("样本采集中…"));
        return;
    }

    const int ml = 46, mr = 18, mt = 24, mb = 26;
    const QRectF ch(ml, mt, width() - ml - mr, height() - mt - mb);
    if (ch.width() < 40 || ch.height() < 40)
        return;

    const double span = (m_maxV > m_minV) ? (m_maxV - m_minV) : 1.0;

    QFont f = p.font();
    f.setPointSize(8);
    p.setFont(f);

    // 网格 + 纵轴刻度
    const int gridN = 4;
    for (int i = 0; i <= gridN; ++i) {
        const qreal yy = ch.bottom() - ch.height() * i / gridN;
        const double val = m_minV + span * i / gridN;
        p.setPen(QPen(QColor(30, 40, 56), 1));
        p.drawLine(QPointF(ch.left(), yy), QPointF(ch.right(), yy));
        p.setPen(QColor(122, 138, 160));
        p.drawText(QRectF(0, yy - 8, ml - 6, 16), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(val, 'f', 0) + m_unit);
    }

    // 折线坐标
    QVector<QPointF> pts;
    for (int i = 0; i < m_samples.size(); ++i) {
        const double v = qBound(m_minV, m_samples.at(i), m_maxV);
        pts << QPointF(ch.left() + ch.width() * i / (m_samples.size() - 1),
                       ch.bottom() - ch.height() * (v - m_minV) / span);
    }

    // 半透明面积填充
    QPainterPath fillPath;
    fillPath.moveTo(pts.first().x(), ch.bottom());
    for (int i = 0; i < pts.size(); ++i)
        fillPath.lineTo(pts.at(i));
    fillPath.lineTo(pts.last().x(), ch.bottom());
    fillPath.closeSubpath();
    p.fillPath(fillPath, QColor(0, 200, 130, 36));

    // 折线
    QPolygonF poly;
    for (int i = 0; i < pts.size(); ++i)
        poly << pts.at(i);
    p.setPen(QPen(QColor(0, 214, 134), 2));
    p.drawPolyline(poly);

    // 最新值标记(标签框水平钳制在部件内, 防窄图裁剪)
    const QPointF last = pts.last();
    p.setBrush(QColor(0, 214, 134));
    p.setPen(Qt::NoPen);
    p.drawEllipse(last, 3, 3);
    p.setPen(QColor(214, 244, 230));
    QFont vf = p.font();
    vf.setBold(true);
    p.setFont(vf);
    const qreal lx = qBound(4.0, last.x() - 70.0, qMax(4.0, width() - 144.0));
    p.drawText(QRectF(lx, last.y() - 22, 140, 16), Qt::AlignHCenter,
               QString::number(m_samples.last(), 'f', 1) + m_unit);

    // X 轴标签(可选; 按绘图区宽度动态抽稀——每标签至少 64px,
    // 首末贴边防裁剪, 末点未被覆盖时补显)
    if (m_xLabels.size() >= 2) {
        const int n = m_xLabels.size();
        const int maxLabels = qMax(2, int(ch.width() / 64.0));
        const int step = qMax(1, (n + maxLabels - 1) / maxLabels);
        p.setFont(f);
        p.setPen(QColor(122, 138, 160));
        for (int i = 0; i < n; i += step) {
            const qreal x = ch.left() + ch.width() * i / (n - 1);
            qreal lx = x - 28.0;
            if (i == 0)
                lx = ch.left() - 2;
            if (i + step >= n)
                lx = ch.right() - 54.0;
            p.drawText(QRectF(lx, ch.bottom() + 4, 56, 14),
                       Qt::AlignCenter, m_xLabels.at(i));
        }
        if ((n - 1) % step != 0) {   // 末点未被抽稀覆盖时补显
            p.drawText(QRectF(ch.right() - 54.0, ch.bottom() + 4, 56, 14),
                       Qt::AlignCenter, m_xLabels.last());
        }
    }
}
