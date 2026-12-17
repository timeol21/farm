#ifndef EVENTLOGWIDGET_H
#define EVENTLOGWIDGET_H

#include <QGroupBox>
#include <QStringList>
#include <QList>

class QComboBox;
class QLabel;
class QTableWidget;

// 运行日志面板(工人视角的「发生了什么」)
//   · 三级: 信息 / 操作 / 报警, 报警行整行红色, 便于追溯 NG 与人为操作
//   · 上限 500 条, 新条目插到最前, 内存恒定
//   · 支持按级别筛选与整表导出, 导出走主窗口统一通道
class EventLogWidget : public QGroupBox
{
    Q_OBJECT

public:
    enum Level {
        Info  = 0,   // 系统事件: 启动/停止/相机连接
        Oper  = 1,   // 人工操作: 改参数/复位/清空/导出
        Warn  = 2,   // 需要留意: 导出失败/写盘失败
        Alarm = 3    // NG 报警
    };

    explicit EventLogWidget(QWidget *parent = nullptr);

    // 追加一条日志(线程: 仅 GUI 线程; 采集线程请经信号回主线程)
    void add(Level level, const QString &text);

    int count() const { return m_entries.size(); }
    void clearAll();

    // 导出用: 表头与当前(未被筛选隐藏)的行
    QStringList csvHeader() const;
    QList<QStringList> csvRows(bool visibleOnly = true) const;

signals:
    void exportRequested();      // 请求主窗口执行导出

private slots:
    void applyFilter();

private:
    struct Entry {
        QString time;
        Level level = Info;
        QString text;
    };

    static QString levelName(Level l);
    static int levelRank(Level l) { return int(l); }

    QTableWidget *m_table = nullptr;
    QComboBox *m_filter = nullptr;
    QLabel *m_lblCount = nullptr;
    QList<Entry> m_entries;          // 与表格行号一一对应(0 为最新)
    bool m_batch = false;            // 批量插入期间抑制重绘
};

#endif // EVENTLOGWIDGET_H
