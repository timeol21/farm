#ifndef MESCLIENT_H
#define MESCLIENT_H

#include <QObject>
#include <QString>
#include <QStringList>

#include "partdata.h"

class QTimer;
#ifdef WITH_MES
class QNetworkAccessManager;
#endif

// MES / 上位机上报客户端。
//
// 设计取舍:
//   · 网络模块是可选的(QT += network 需要板上有 libqt5network)。未加
//     `CONFIG+=with_mes` 时本类退化为空实现, 只提示一次, 不影响产线运行。
//   · 上报一律"先入队、后发送", 队列在内存(上限 500 条)。网络抖动只影响
//     上报时效, 不影响检测节拍——产线不能因为 MES 挂了就停。
//   · 逐条发送而非并发: RK3568 的网口和 PLC 共用链路时, 并发容易撞车。
//   · 失败不丢, 30 秒后自动重试; 断电不保留(如需要, 可把队列落到 jsonl)。
class MesClient : public QObject
{
    Q_OBJECT

public:
    explicit MesClient(QObject *parent = nullptr);

    // url 为空或 enabled=false 时不发任何请求
    void configure(const QString &url, bool enabled);

    // 单件检测结果
    void reportPart(const PartResult &part, const QString &camId);
    // 班次汇总(交班时调用)
    void reportShift(const QString &shiftName, int total, int ok, double yieldPct,
                     const QString &camId);

    int queueSize() const { return m_queue.size(); }
    bool compiled() const;          // 是否带网络支持编译

signals:
    // 供主窗口写入运行日志(只在状态变化/失败时发, 不逐条刷屏)
    void statusMessage(const QString &msg);

private slots:
    void flush();

private:
    void enqueue(const QString &json);

    QString m_url;
    bool m_enabled = false;
    bool m_warned = false;         // 未编译时只提示一次
    QStringList m_queue;
    QTimer *m_retry = nullptr;

#ifdef WITH_MES
    QNetworkAccessManager *m_nam = nullptr;
    bool m_sending = false;
#endif
};

#endif // MESCLIENT_H
