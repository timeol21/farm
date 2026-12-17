#include "statspage.h"
#include "chartwidgets.h"
#include "partdata.h"

#include <QBrush>
#include <QGroupBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QStringList>
#include <QTableWidget>
#include <QVBoxLayout>

StatsPage::StatsPage(QWidget *parent) : QWidget(parent)
{
    buildUi();
    updateDimensionUi();
}

void StatsPage::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(8);

    // —— 工具行: 维度切换 + 报表导出 ——
    // 维度切换放在最上: 它是本页的"视角开关", 其余图表都跟随它
    QHBoxLayout *tools = new QHBoxLayout;
    tools->setSpacing(6);

    QLabel *lblDim = new QLabel(tr("统计维度"));
    lblDim->setObjectName("caption");
    tools->addWidget(lblDim);

    const QString dimNames[3] = { tr("按小时"), tr("按班次"), tr("按周") };
    for (int i = 0; i < 3; ++i) {
        QPushButton *b = new QPushButton(dimNames[i]);
        b->setObjectName(QStringLiteral("segBtn"));
        b->setCheckable(true);
        b->setFixedHeight(30);
        b->setMinimumWidth(84);
        connect(b, &QPushButton::clicked, this, [this, i] {
            setDimension(static_cast<Dimension>(i));
        });
        tools->addWidget(b);
        m_dimBtns[i] = b;
    }

    QLabel *hint = new QLabel(tr("切换后趋势 / 帕累托 / 明细 / 摘要同步更新"));
    hint->setObjectName("caption");
    tools->addSpacing(10);
    tools->addWidget(hint);
    tools->addStretch(1);

    QPushButton *btnWeek = new QPushButton(tr("导出本周报表"));
    QPushButton *btnMonth = new QPushButton(tr("导出本月报表"));
    btnWeek->setFixedHeight(30);
    btnMonth->setFixedHeight(30);
    btnWeek->setToolTip(tr("近 7 天逐日明细 + 汇总(CSV, Excel 可直接打开)"));
    btnMonth->setToolTip(tr("近 30 天逐日明细 + 汇总(CSV, Excel 可直接打开)"));
    connect(btnWeek, &QPushButton::clicked, this, &StatsPage::weekReportRequested);
    connect(btnMonth, &QPushButton::clicked, this, &StatsPage::monthReportRequested);
    tools->addWidget(btnWeek);
    tools->addWidget(btnMonth);

    // —— 上排: 零件级趋势 + 维度趋势 + 帕累托 ——
    QHBoxLayout *top = new QHBoxLayout;

    QGroupBox *gbTrend = new QGroupBox(tr("良率趋势 (最近 120 件)"));
    QVBoxLayout *lt = new QVBoxLayout(gbTrend);
    lt->setContentsMargins(4, 2, 4, 4);
    m_trend = new TrendChart;
    m_trend->setData(QVector<double>(), 0.0, 100.0, QStringLiteral("%"));
    lt->addWidget(m_trend);

    m_gbDim = new QGroupBox(tr("小时良率 (最近 24 小时)"));
    QVBoxLayout *lh = new QVBoxLayout(m_gbDim);
    lh->setContentsMargins(4, 2, 4, 4);
    m_dimTrend = new TrendChart;
    m_dimTrend->setData(QVector<double>(), 0.0, 100.0, QStringLiteral("%"));
    lh->addWidget(m_dimTrend);

    QGroupBox *gbPareto = new QGroupBox(tr("缺陷帕累托图 (当前维度)"));
    QVBoxLayout *lp = new QVBoxLayout(gbPareto);
    lp->setContentsMargins(4, 2, 4, 4);
    m_pareto = new BarChart;
    lp->addWidget(m_pareto);

    top->addWidget(gbTrend, 3);
    top->addWidget(m_gbDim, 3);
    top->addWidget(gbPareto, 2);

    // —— 下排: 分类明细 + 摘要 ——
    QHBoxLayout *bottom = new QHBoxLayout;

    QGroupBox *gbClass = new QGroupBox(tr("缺陷分类明细 (当前维度)"));
    QVBoxLayout *lc = new QVBoxLayout(gbClass);
    lc->setContentsMargins(4, 2, 4, 4);
    m_classTable = new QTableWidget(0, 3);
    m_classTable->setHorizontalHeaderLabels(QStringList() << tr("缺陷类型")
                                           << tr("数量") << tr("占比"));
    m_classTable->verticalHeader()->setVisible(false);
    m_classTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_classTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_classTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_classTable->setAlternatingRowColors(true);
    m_classTable->setShowGrid(false);
    m_classTable->setWordWrap(false);
    m_classTable->verticalHeader()->setDefaultSectionSize(26);
    lc->addWidget(m_classTable);

    QGroupBox *gbSum = new QGroupBox(tr("分析摘要"));
    QVBoxLayout *ls = new QVBoxLayout(gbSum);
    m_lblSummary = new QLabel(tr("暂无数据。"));
    m_lblSummary->setWordWrap(true);
    m_lblSummary->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_lblSummary->setStyleSheet(QStringLiteral("font-size:12pt; color:#cfe0f2;"));
    ls->addWidget(m_lblSummary);
    ls->addStretch();

    bottom->addWidget(gbClass, 3);
    bottom->addWidget(gbSum, 2);

    root->addLayout(tools);
    root->addLayout(top, 3);
    root->addLayout(bottom, 2);
}

void StatsPage::setDimension(Dimension dim)
{
    // 重复点击当前维度: 只把选中态纠正回来(Qt 已把它切成未选中), 不触发重算
    if (dim == m_dim) {
        updateDimensionUi();
        return;
    }
    m_dim = dim;
    updateDimensionUi();
    emit dimensionChanged(int(dim));
}

void StatsPage::updateDimensionUi()
{
    for (int i = 0; i < 3; ++i)
        m_dimBtns[i]->setChecked(int(m_dim) == i);

    switch (m_dim) {
    case DimShift:
        m_gbDim->setTitle(tr("班次良率 (最近 21 班)"));
        break;
    case DimWeek:
        m_gbDim->setTitle(tr("周良率 (最近 8 周)"));
        break;
    default:
        m_gbDim->setTitle(tr("小时良率 (最近 24 小时)"));
        break;
    }
}

void StatsPage::refresh(const StatsData &data)
{
    m_last = data;

    QStringList names;
    for (int i = 0; i < defectCategoryCount(); ++i)
        names << defectCategoryName(i);

    // 零件级趋势(与维度无关)
    m_trend->setData(data.yieldTrend, 0.0, 100.0, QStringLiteral("%"));

    // 维度趋势: 无数据的时段已被主窗口剔除, 这里直接画
    m_dimTrend->setData(data.seriesYield, 0.0, 100.0, QStringLiteral("%"),
                        data.seriesLabels);

    // 帕累托与明细跟随维度: 展示"当前区间"的缺陷构成, 而不是全期
    QVector<int> dimDefects = data.seriesDefects;
    if (dimDefects.isEmpty())
        dimDefects = data.defectCounts;
    m_pareto->setData(dimDefects, names);

    int dimNg = 0;
    for (int i = 0; i < dimDefects.size(); ++i)
        dimNg += dimDefects.at(i);

    m_classTable->setUpdatesEnabled(false);
    m_classTable->setRowCount(defectCategoryCount());
    for (int i = 0; i < defectCategoryCount(); ++i) {
        const int cnt = (i < dimDefects.size()) ? dimDefects.at(i) : 0;
        const QString ratio = dimNg > 0
                ? QString::number(100.0 * cnt / dimNg, 'f', 1) + QStringLiteral("%")
                : QStringLiteral("—");

        const QString texts[3] = { defectCategoryName(i), QString::number(cnt), ratio };
        for (int c = 0; c < 3; ++c) {
            QTableWidgetItem *it = new QTableWidgetItem(texts[c]);
            it->setTextAlignment(Qt::AlignCenter);
            it->setFlags(it->flags() & ~Qt::ItemIsEditable);
            if (c == 1 && cnt > 0)
                it->setForeground(QBrush(QColor(255, 152, 92)));
            m_classTable->setItem(i, c, it);
        }
    }
    m_classTable->setUpdatesEnabled(true);

    // —— 摘要 ——
    if (data.total == 0) {
        m_lblSummary->setText(tr("暂无数据。\n开始检测后本页会自动刷新。"));
        return;
    }

    const double yield = 100.0 * data.ok / data.total;
    QString text = tr("累计检测 %1 件, OK %2 件, NG %3 件, 良率 %4%。")
            .arg(data.total).arg(data.ok).arg(data.ng)
            .arg(QString::number(yield, 'f', 1));

    // 维度用词, 让工人读懂"最差的是哪个班 / 哪一周"
    const QString unit = (m_dim == DimShift) ? tr("班次")
                       : (m_dim == DimWeek)  ? tr("周") : tr("小时");

    if (!data.seriesYield.isEmpty()) {
        int best = 0, worst = 0;
        for (int i = 1; i < data.seriesYield.size(); ++i) {
            if (data.seriesYield.at(i) > data.seriesYield.at(best))
                best = i;
            if (data.seriesYield.at(i) < data.seriesYield.at(worst))
                worst = i;
        }
        const QString bestTag = (best < data.seriesLabels.size())
                ? data.seriesLabels.at(best) : QStringLiteral("—");
        const QString worstTag = (worst < data.seriesLabels.size())
                ? data.seriesLabels.at(worst) : QStringLiteral("—");
        text += tr("\n%1维度共 %2 个有效时间段: %3 最好(%4%), %5 最差(%6%)。")
                .arg(unit).arg(data.seriesYield.size())
                .arg(bestTag).arg(QString::number(data.seriesYield.at(best), 'f', 1))
                .arg(worstTag).arg(QString::number(data.seriesYield.at(worst), 'f', 1));
    } else {
        text += tr("\n当前维度暂无有效数据(尚未产出或已复位)。");
    }

    int mainDefect = -1, mainCnt = 0;
    for (int i = 0; i < dimDefects.size(); ++i) {
        if (dimDefects.at(i) > mainCnt) {
            mainCnt = dimDefects.at(i);
            mainDefect = i;
        }
    }
    if (mainDefect >= 0 && mainCnt > 0 && dimNg > 0)
        text += tr("\n当前维度主要缺陷为「%1」, 共 %2 次, 占该区间 NG 的 %3%。")
                .arg(defectCategoryName(mainDefect)).arg(mainCnt)
                .arg(QString::number(100.0 * mainCnt / dimNg, 'f', 1));
    else
        text += tr("\n当前维度无外观缺陷记录。");

    m_lblSummary->setText(text);
}
