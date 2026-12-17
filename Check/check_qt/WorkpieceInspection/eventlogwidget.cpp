#include "eventlogwidget.h"

#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QBrush>
#include <QColor>
#include <QDate>

namespace {
const int kMaxEntries = 500;
}

EventLogWidget::EventLogWidget(QWidget *parent) : QGroupBox(tr("运行日志"), parent)
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(4, 2, 4, 4);
    root->setSpacing(4);

    QHBoxLayout *bar = new QHBoxLayout;
    bar->setSpacing(6);
    m_filter = new QComboBox;
    m_filter->addItems(QStringList() << tr("全部") << tr("仅报警") << tr("仅操作"));
    m_filter->setMinimumWidth(84);
    connect(m_filter, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &EventLogWidget::applyFilter);

    m_lblCount = new QLabel(tr("共 0 条"));
    m_lblCount->setObjectName("caption");

    QPushButton *btnExport = new QPushButton(tr("导出"));
    btnExport->setToolTip(tr("把运行日志导出为 CSV(可直接发微信/邮件)"));
    connect(btnExport, &QPushButton::clicked, this, &EventLogWidget::exportRequested);

    bar->addWidget(m_filter);
    bar->addWidget(m_lblCount, 1);
    bar->addWidget(btnExport);
    root->addLayout(bar);

    m_table = new QTableWidget(0, 3);
    m_table->setObjectName(QStringLiteral("logTable"));
    m_table->setHorizontalHeaderLabels(QStringList() << tr("时间") << tr("级别") << tr("内容"));
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(22);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_table->setColumnWidth(0, 58);
    m_table->setColumnWidth(1, 42);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setWordWrap(false);                      // 固定行高, 省布局计算
    m_table->setTextElideMode(Qt::ElideRight);
    m_table->setShowGrid(false);
    m_table->setAlternatingRowColors(true);
    m_table->setFocusPolicy(Qt::NoFocus);
    root->addWidget(m_table, 1);
}

QString EventLogWidget::levelName(Level l)
{
    switch (l) {
    case Oper:  return tr("操作");
    case Warn:  return tr("注意");
    case Alarm: return tr("报警");
    default:    return tr("信息");
    }
}

void EventLogWidget::add(Level level, const QString &text)
{
    Entry e;
    e.time = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
    e.level = level;
    e.text = text;
    m_entries.prepend(e);

    QColor c;
    switch (level) {
    case Alarm: c = QColor(0xff, 0x5f, 0x5f); break;
    case Warn:  c = QColor(0xff, 0xb0, 0x42); break;
    case Oper:  c = QColor(0x6f, 0xa8, 0xff); break;
    default:    c = QColor(0x9f, 0xb4, 0xd0); break;
    }

    // 一次插入 3 个单元格, 期间关闭重绘, 避免 3 次局部刷新
    m_table->setUpdatesEnabled(false);
    m_table->insertRow(0);
    QTableWidgetItem *itTime = new QTableWidgetItem(e.time);
    QTableWidgetItem *itLv = new QTableWidgetItem(levelName(level));
    QTableWidgetItem *itTxt = new QTableWidgetItem(text);
    QTableWidgetItem *cells[3] = { itTime, itLv, itTxt };
    for (int i = 0; i < 3; ++i) {
        cells[i]->setTextAlignment(i == 2 ? (Qt::AlignLeft | Qt::AlignVCenter)
                                          : Qt::AlignCenter);
        cells[i]->setFlags(cells[i]->flags() & ~Qt::ItemIsEditable);
        if (i == 2)
            cells[i]->setForeground(QBrush(c));
        else if (i == 1)
            cells[i]->setForeground(QBrush(c));
        m_table->setItem(0, i, cells[i]);
    }

    while (m_entries.size() > kMaxEntries) {
        m_entries.removeLast();
        m_table->removeRow(m_table->rowCount() - 1);
    }
    m_table->setUpdatesEnabled(true);

    // 新行遵守当前筛选
    const int f = m_filter ? m_filter->currentIndex() : 0;
    const bool hidden = (f == 1 && level != Alarm) || (f == 2 && level != Oper && level != Warn);
    if (hidden)
        m_table->setRowHidden(0, true);

    m_table->scrollToTop();
    int visible = 0;
    for (int r = 0; r < m_table->rowCount(); ++r)
        if (!m_table->isRowHidden(r))
            ++visible;
    m_lblCount->setText(tr("共 %1 条 · 显示 %2").arg(m_entries.size()).arg(visible));
}

void EventLogWidget::applyFilter()
{
    const int f = m_filter->currentIndex();
    for (int r = 0; r < m_table->rowCount() && r < m_entries.size(); ++r) {
        const Level lv = m_entries.at(r).level;
        bool match = true;
        if (f == 1)
            match = (lv == Alarm);
        else if (f == 2)
            match = (lv == Oper || lv == Warn);
        m_table->setRowHidden(r, !match);
    }
    int visible = 0;
    for (int r = 0; r < m_table->rowCount(); ++r)
        if (!m_table->isRowHidden(r))
            ++visible;
    m_lblCount->setText(tr("共 %1 条 · 显示 %2").arg(m_entries.size()).arg(visible));
}

void EventLogWidget::clearAll()
{
    m_table->setRowCount(0);
    m_entries.clear();
    m_lblCount->setText(tr("共 0 条 · 显示 0"));
}

QStringList EventLogWidget::csvHeader() const
{
    return QStringList() << tr("时间") << tr("级别") << tr("内容") << tr("日期");
}

QList<QStringList> EventLogWidget::csvRows(bool visibleOnly) const
{
    QList<QStringList> rows;
    const QString date = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
    for (int r = 0; r < m_table->rowCount() && r < m_entries.size(); ++r) {
        if (visibleOnly && m_table->isRowHidden(r))
            continue;
        const Entry &e = m_entries.at(r);
        QStringList row;
        row << e.time << levelName(e.level) << e.text << date;
        rows << row;
    }
    return rows;
}
