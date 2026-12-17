#include "alarmpage.h"
#include "csvutil.h"
#include "nggallerywidget.h"

#include <QApplication>
#include <QBrush>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QStringList>
#include <QTableWidget>
#include <QVBoxLayout>

AlarmPage::AlarmPage(QWidget *parent) : QWidget(parent)
{
    buildUi();

    // 报警持久化: ~/.local/share/ZTL/WorkpieceInspection/alarms.jsonl
    m_storePath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(m_storePath);
    m_storePath += QStringLiteral("/alarms.jsonl");
    loadPersisted();
}

void AlarmPage::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(8);

    QGroupBox *gb = new QGroupBox(tr("NG 报警记录 (最多保留 500 条)"));
    QVBoxLayout *l = new QVBoxLayout(gb);
    l->setContentsMargins(4, 2, 4, 4);

    m_table = new QTableWidget(0, 4);
    m_table->setHorizontalHeaderLabels(QStringList() << tr("时间") << tr("工件编号")
                                       << tr("缺陷类型") << tr("实测尺寸 (mm)"));
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setAlternatingRowColors(true);
    m_table->setShowGrid(false);
    m_table->verticalHeader()->setDefaultSectionSize(28);
    l->addWidget(m_table);

    QHBoxLayout *btns = new QHBoxLayout;
    m_lblCount = new QLabel(tr("报警总数: 0"));
    m_lblCount->setObjectName("caption");

    // 按缺陷类型筛选
    QLabel *lblFilter = new QLabel(tr("筛选:"));
    lblFilter->setObjectName("caption");
    m_filter = new QComboBox;
    m_filter->addItem(tr("全部缺陷"));
    for (int i = 0; i < defectCategoryCount(); ++i)
        m_filter->addItem(defectCategoryName(i));
    connect(m_filter, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &AlarmPage::applyFilter);

    // 双击运行期报警行 -> 请求主画面回放(历史恢复行无图像数据, 越界即忽略)
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        if (row >= 0 && row < m_parts.size())
            emit replayRequested(m_parts.at(row));
    });

    // 右键菜单: 回放 / 复制工件编号
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &QTableWidget::customContextMenuRequested, this,
            [this](const QPoint &pos) {
        const int row = m_table->rowAt(pos.y());
        if (row < 0)
            return;
        QMenu menu(this);
        QAction *actReplay = nullptr;
        if (row < m_parts.size())
            actReplay = menu.addAction(tr("回放该画面"));
        QAction *actCopy = menu.addAction(tr("复制工件编号"));
        QAction *chosen = menu.exec(m_table->viewport()->mapToGlobal(pos));
        if (actReplay && chosen == actReplay) {
            emit replayRequested(m_parts.at(row));
        } else if (chosen == actCopy) {
            QTableWidgetItem *it = m_table->item(row, 1);
            if (it)
                QApplication::clipboard()->setText(it->text());
        }
    });

    QPushButton *btnExport = new QPushButton(tr("导出 CSV"));
    QPushButton *btnClear = new QPushButton(tr("清空记录"));
    btnClear->setObjectName("btnExit");
    btns->addWidget(m_lblCount);
    btns->addStretch();
    btns->addWidget(lblFilter);
    btns->addWidget(m_filter);
    btns->addSpacing(12);
    btns->addWidget(btnExport);
    btns->addWidget(btnClear);

    connect(btnExport, &QPushButton::clicked, this, &AlarmPage::exportCsv);
    connect(btnClear, &QPushButton::clicked, this, &AlarmPage::clearAlarms);

    l->addLayout(btns);
    root->addWidget(gb);

    // NG 图像墙: 只占 122px, 但把"这条报警长什么样"直接摆到眼前
    m_gallery = new NgGalleryWidget;
    m_gallery->setFixedHeight(122);
    root->addWidget(m_gallery);
}

void AlarmPage::addAlarm(const PartResult &part)
{
    ++m_count;
    appendPersisted(part);
    m_parts.prepend(part);           // 行号 0..m_parts.size()-1 与表格运行期行对应
    while (m_parts.size() > 500)
        m_parts.removeLast();
    m_table->insertRow(0);

    const QColor ng(255, 99, 99);
    auto setItem = [this](int col, const QString &text, const QColor *color) {
        QTableWidgetItem *it = new QTableWidgetItem(text);
        it->setTextAlignment(Qt::AlignCenter);
        it->setFlags(it->flags() & ~Qt::ItemIsEditable);
        if (color)
            it->setForeground(QBrush(*color));
        m_table->setItem(0, col, it);
    };

    setItem(0, QDateTime::fromMSecsSinceEpoch(part.timestampMs)
                .toString(QStringLiteral("MM-dd hh:mm")), static_cast<const QColor *>(nullptr));
    setItem(1, part.serial, static_cast<const QColor *>(nullptr));
    setItem(2, part.defectName, &ng);
    setItem(3, QString::number(part.outerDim, 'f', 2),
            part.dimOk ? static_cast<const QColor *>(nullptr) : &ng);

    while (m_table->rowCount() > 500)
        m_table->removeRow(m_table->rowCount() - 1);
    applyFilter();   // 新行遵守当前筛选, 并同步刷新计数
}

void AlarmPage::addShot(const QString &serial, const QString &defect, const QPixmap &shot)
{
    if (m_gallery)
        m_gallery->addShot(serial, defect, shot);
}

void AlarmPage::applyFilter()
{
    const int filterIndex = m_filter->currentIndex() - 1;   // -1 = 全部缺陷
    for (int r = 0; r < m_table->rowCount(); ++r) {
        QTableWidgetItem *it = m_table->item(r, 2);         // 缺陷类型列
        const bool match = (filterIndex < 0)
                || (it && it->text() == defectCategoryName(filterIndex));
        m_table->setRowHidden(r, !match);
    }
    updateCountLabel();
}

// 一条 NG 追加写入 JSONL 文件(断电/重启后可恢复); 超 1MB 轮转为 .old
void AlarmPage::appendPersisted(const PartResult &part)
{
    QFile file(m_storePath);
    if (file.size() > 1024 * 1024) {
        QFile::remove(m_storePath + QStringLiteral(".old"));
        file.rename(m_storePath + QStringLiteral(".old"));
    }
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        return;

    QJsonObject o;
    o.insert(QStringLiteral("time"), QDateTime::fromMSecsSinceEpoch(part.timestampMs)
             .toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
    o.insert(QStringLiteral("serial"), part.serial);
    o.insert(QStringLiteral("defect"), part.defectName);
    o.insert(QStringLiteral("dim"), part.outerDim);
    o.insert(QStringLiteral("dimOk"), part.dimOk);
    file.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    file.write("\n");
    file.close();
}

// 启动恢复: 只取文件末尾最多 500 行(最新)填表; m_count = 全部历史条数
void AlarmPage::loadPersisted()
{
    QFile file(m_storePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return;

    QStringList lines;
    while (!file.atEnd())
        lines << QString::fromUtf8(file.readLine()).trimmed();
    file.close();
    m_count = lines.size();

    const QColor ng(255, 99, 99);
    const int start = qMax(0, lines.size() - 500);
    for (int i = start; i < lines.size(); ++i) {
        const QJsonObject o = QJsonDocument::fromJson(lines.at(i).toUtf8()).object();
        if (o.isEmpty())
            continue;   // 崩溃导致的残缺行直接跳过
        m_table->insertRow(0);
        auto setItem = [this, &ng](int col, const QString &text, bool red) {
            QTableWidgetItem *it = new QTableWidgetItem(text);
            it->setTextAlignment(Qt::AlignCenter);
            it->setFlags(it->flags() & ~Qt::ItemIsEditable);
            if (red)
                it->setForeground(QBrush(ng));
            m_table->setItem(0, col, it);
        };
        setItem(0, o.value(QStringLiteral("time")).toString(), false);
        setItem(1, o.value(QStringLiteral("serial")).toString(), false);
        setItem(2, o.value(QStringLiteral("defect")).toString(), true);
        setItem(3, QString::number(o.value(QStringLiteral("dim")).toDouble(), 'f', 2),
                !o.value(QStringLiteral("dimOk")).toBool());
    }
    applyFilter();
}

void AlarmPage::clearAlarms()
{
    const QMessageBox::StandardButton btn = QMessageBox::question(
                this, tr("清空报警"), tr("确认清空全部报警记录?\n(本地持久化文件将一并删除)"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (btn != QMessageBox::Yes)
        return;
    m_table->setRowCount(0);
    m_parts.clear();
    m_count = 0;
    if (m_gallery)
        m_gallery->clearAll();
    QFile::remove(m_storePath);
    updateCountLabel();
}

void AlarmPage::exportCsv()
{
    exportCsvTo(QString());
}

bool AlarmPage::exportCsvTo(const QString &path)
{
    // 只导出当前筛选下可见的行(与分析口径一致)
    int visible = 0;
    for (int r = 0; r < m_table->rowCount(); ++r)
        if (!m_table->isRowHidden(r))
            ++visible;
    if (visible == 0) {
        if (path.isEmpty())
            QMessageBox::information(this, tr("导出"),
                                     tr("当前筛选下没有可导出的数据。\n请先在筛选中切换回「全部缺陷」。"));
        return false;
    }

    QStringList header;
    for (int c = 0; c < m_table->columnCount(); ++c) {
        QTableWidgetItem *h = m_table->horizontalHeaderItem(c);
        header << (h ? h->text() : QString());
    }

    QList<QStringList> rows;
    rows.reserve(visible);
    for (int r = 0; r < m_table->rowCount(); ++r) {
        if (m_table->isRowHidden(r))
            continue;
        QStringList row;
        row.reserve(m_table->columnCount());
        for (int c = 0; c < m_table->columnCount(); ++c) {
            QTableWidgetItem *it = m_table->item(r, c);
            row << (it ? it->text() : QString());
        }
        rows << row;
    }

    // 附加汇总: 导出时间/筛选条件/行数, 与主画面导出语义对齐
    QStringList summary;
    summary << QString();
    summary << tr("=== 报警导出汇总 ===");
    summary << tr("导出时间,%1").arg(QDateTime::currentDateTime()
                                     .toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
    summary << tr("筛选条件,%1").arg(m_filter->currentText());
    summary << tr("导出行数,%1").arg(visible);
    summary << tr("报警总数,%1").arg(m_count);

    if (path.isEmpty()) {
        const QString name = tr("NG报警记录_%1.csv")
                .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmm")));
        return saveCsvWithDialog(this, name, header, rows, summary);
    }

    QString err;
    return writeCsvFile(path, header, rows, summary, &err);
}

void AlarmPage::updateCountLabel()
{
    int visible = 0;
    for (int r = 0; r < m_table->rowCount(); ++r)
        if (!m_table->isRowHidden(r))
            ++visible;
    m_lblCount->setText(tr("报警总数: %1  (当前显示 %2)").arg(m_count).arg(visible));
}
