#ifndef NGGALLERYWIDGET_H
#define NGGALLERYWIDGET_H

#include <QGroupBox>
#include <QList>
#include <QPixmap>
#include <QString>

class QListWidget;
class QListWidgetItem;

// NG 图像墙: 保留最近 20 张判定后的画面缩略图, 双击放大。
// 图像来源是主画面控件的 grab(已含缺陷红框与尺寸标注), 因此不依赖算法出图;
// 换相机通道后同样可用。每张按 320×200 存储(约 256KB), 20 张约 5MB。
class NgGalleryWidget : public QGroupBox
{
    Q_OBJECT

public:
    explicit NgGalleryWidget(QWidget *parent = nullptr);

    // shot 可为空(相机断开/演示模式抓不到图时, 仍保留一条记录占位)
    void addShot(const QString &serial, const QString &defect, const QPixmap &shot);
    int shotCount() const { return m_shots.size(); }
    void clearAll();

private slots:
    void onItemDoubleClicked(QListWidgetItem *item);

private:
    struct Shot {
        QString serial;
        QString defect;
        QString time;
        QPixmap image;
    };

    QListWidget *m_list = nullptr;
    QList<Shot> m_shots;
};

#endif // NGGALLERYWIDGET_H
