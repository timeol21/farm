#include "nggallerywidget.h"

#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>

namespace {
const int kMaxShots   = 20;
const int kThumbW     = 128;
const int kThumbH     = 80;
const int kStoreW     = 320;      // 存储尺寸: 放大到 ~3 倍仍可辨
const int kStoreH     = 200;
}

NgGalleryWidget::NgGalleryWidget(QWidget *parent) : QGroupBox(tr("NG 图像 (双击放大)"), parent)
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(4, 2, 4, 4);
    root->setSpacing(4);

    m_list = new QListWidget;
    m_list->setObjectName(QStringLiteral("ngGallery"));
    m_list->setViewMode(QListView::IconMode);
    m_list->setFlow(QListView::LeftToRight);
    m_list->setWrapping(false);                  // 单行横向滚动, 不占两行高度
    m_list->setResizeMode(QListView::Adjust);
    m_list->setMovement(QListView::Static);
    m_list->setIconSize(QSize(kThumbW, kThumbH));
    m_list->setGridSize(QSize(kThumbW + 12, kThumbH + 26));
    m_list->setSpacing(2);
    m_list->setUniformItemSizes(true);           // 免去逐项尺寸测量
    m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setTextElideMode(Qt::ElideRight);
    root->addWidget(m_list);

    connect(m_list, &QListWidget::itemDoubleClicked,
            this, &NgGalleryWidget::onItemDoubleClicked);
}

void NgGalleryWidget::addShot(const QString &serial, const QString &defect, const QPixmap &shot)
{
    Shot s;
    s.serial = serial;
    s.defect = defect;
    s.time = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
    if (!shot.isNull())
        s.image = shot.scaled(kStoreW, kStoreH, Qt::KeepAspectRatio, Qt::SmoothTransformation);

    QListWidgetItem *item = new QListWidgetItem;
    if (!s.image.isNull())
        item->setIcon(QIcon(s.image));
    item->setText(serial);
    item->setToolTip(QStringLiteral("%1 · %2 · %3\n双击放大").arg(serial, defect, s.time));
    item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
    item->setSizeHint(QSize(kThumbW + 8, kThumbH + 22));

    m_list->insertItem(0, item);                 // 最新的在最左
    m_shots.prepend(s);

    while (m_shots.size() > kMaxShots) {
        m_shots.removeLast();
        delete m_list->takeItem(m_list->count() - 1);
    }
}

void NgGalleryWidget::clearAll()
{
    m_list->clear();
    m_shots.clear();
}

void NgGalleryWidget::onItemDoubleClicked(QListWidgetItem *item)
{
    const int row = m_list->row(item);
    if (row < 0 || row >= m_shots.size())
        return;
    const Shot &s = m_shots.at(row);

    QDialog dlg(this);
    dlg.setWindowTitle(tr("NG 图像 · %1").arg(s.serial));
    QVBoxLayout *lay = new QVBoxLayout(&dlg);

    QLabel *lbl = new QLabel;
    lbl->setAlignment(Qt::AlignCenter);
    if (s.image.isNull())
        lbl->setText(tr("该记录没有图像(演示模式或相机断开)"));
    else
        lbl->setPixmap(s.image);                 // 原始存储尺寸, 不拉伸免得糊
    lay->addWidget(lbl);

    QLabel *info = new QLabel(tr("%1 · %2 · %3").arg(s.serial, s.defect, s.time));
    info->setAlignment(Qt::AlignCenter);
    info->setObjectName(QStringLiteral("caption"));
    lay->addWidget(info);

    QDialogButtonBox *btns = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    lay->addWidget(btns);

    dlg.exec();
}
