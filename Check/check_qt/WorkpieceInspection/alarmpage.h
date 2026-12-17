#ifndef ALARMPAGE_H
#define ALARMPAGE_H

#include <QWidget>
#include "partdata.h"
#include <QComboBox>

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;
class NgGalleryWidget;
class QPixmap;

// 报警记录页: NG 工件实时入表, 支持按缺陷类型筛选、清空与 CSV 导出;
// 运行期报警可双击回放画面(历史恢复行无图像数据, 不响应回放)
class AlarmPage : public QWidget
{
    Q_OBJECT

public:
    explicit AlarmPage(QWidget *parent = nullptr);

    void addAlarm(const PartResult &part);   // NG 工件入报警
    int alarmCount() const { return m_count; }

    // NG 图像墙: 主窗口在扫描结束后抓一张画面送进来(与报警行同序)
    void addShot(const QString &serial, const QString &defect, const QPixmap &shot);

    // 导出接口(与主窗口导出通道同口径)
    //   path 为空 -> 弹保存对话框; 指定路径 -> 静默写入, 供脚本/上位机调用
    bool exportCsvTo(const QString &path = QString());

signals:
    void replayRequested(const PartResult &part);   // 双击运行期报警行

private slots:
    void clearAlarms();
    void exportCsv();
    void applyFilter();                      // 按缺陷类型筛选(隐藏不匹配行)

private:
    void buildUi();
    void updateCountLabel();
    void loadPersisted();                // 启动时恢复历史报警(JSONL, 最近500条)
    void appendPersisted(const PartResult &part);  // NG 落盘(1MB 轮转 .old)

    QTableWidget *m_table = nullptr;
    QComboBox *m_filter = nullptr;
    QLabel *m_lblCount = nullptr;
    NgGalleryWidget *m_gallery = nullptr;
    QString m_storePath;                 // alarms.jsonl 完整路径
    QList<PartResult> m_parts;           // 运行期报警的检测结果(与表格行号对应, 供回放)
    int m_count = 0;
};

#endif // ALARMPAGE_H
