#include "mesclient.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QUrl>

#ifdef WITH_MES
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#endif

namespace {
const int kMaxQueue = 500;      // 断网时的内存上限, 超出丢最旧的
const int kRetryMs  = 30000;    // 失败重试周期
}

MesClient::MesClient(QObject *parent) : QObject(parent)
{
#ifdef WITH_MES
    m_nam = new QNetworkAccessManager(this);
#endif

    m_retry = new QTimer(this);
    m_retry->setInterval(kRetryMs);
    connect(m_retry, &QTimer::timeout, this, &MesClient::flush);
}

bool MesClient::compiled() const
{
#ifdef WITH_MES
    return true;
#else
    return false;
#endif
}

void MesClient::configure(const QString &url, bool enabled)
{
    m_url = url.trimmed();
    m_enabled = enabled && !m_url.isEmpty();

    if (!m_enabled) {
        m_retry->stop();
        return;
    }
    if (!compiled()) {
        if (!m_warned) {
            m_warned = true;
            emit statusMessage(tr("MES 上报已勾选, 但程序未带网络支持编译(CONFIG+=with_mes)"));
        }
        return;
    }
    if (!m_retry->isActive())
        m_retry->start();
}

void MesClient::enqueue(const QString &json)
{
    m_queue.append(json);
    while (m_queue.size() > kMaxQueue)
        m_queue.removeFirst();
}

void MesClient::reportPart(const PartResult &part, const QString &camId)
{
    if (!m_enabled)
        return;
    if (!compiled()) {
        if (!m_warned) {
            m_warned = true;
            emit statusMessage(tr("MES 上报未生效: 编译时未加 CONFIG+=with_mes"));
        }
        return;
    }

    QJsonObject o;
    o.insert(QStringLiteral("time"),
             QDateTime::fromMSecsSinceEpoch(part.timestampMs)
                 .toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
    o.insert(QStringLiteral("station"), camId);
    o.insert(QStringLiteral("serial"), part.serial);
    o.insert(QStringLiteral("result"), part.ok ? QStringLiteral("OK") : QStringLiteral("NG"));
    o.insert(QStringLiteral("defect"), part.defectName);
    o.insert(QStringLiteral("category"), part.category);
    o.insert(QStringLiteral("dim"), part.outerDim);
    o.insert(QStringLiteral("nominal"), part.nominalDim);
    o.insert(QStringLiteral("tol"), part.tol);
    o.insert(QStringLiteral("dimOk"), part.dimOk);
    o.insert(QStringLiteral("ms"), part.detectMs);

    enqueue(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
    flush();
}

void MesClient::reportShift(const QString &shiftName, int total, int ok,
                            double yieldPct, const QString &camId)
{
    if (!m_enabled || !compiled())
        return;

    QJsonObject o;
    o.insert(QStringLiteral("type"), QStringLiteral("shift"));
    o.insert(QStringLiteral("time"),
             QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
    o.insert(QStringLiteral("station"), camId);
    o.insert(QStringLiteral("shift"), shiftName);
    o.insert(QStringLiteral("total"), total);
    o.insert(QStringLiteral("ok"), ok);
    o.insert(QStringLiteral("yield"), QString::number(yieldPct, 'f', 1));

    enqueue(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
    flush();
}

void MesClient::flush()
{
#ifdef WITH_MES
    if (!m_enabled || m_url.isEmpty() || m_sending || m_queue.isEmpty())
        return;

    m_sending = true;
    const QByteArray body = m_queue.first().toUtf8();

    QNetworkRequest req{QUrl(m_url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader,
                  QStringLiteral("application/json; charset=utf-8"));
    QNetworkReply *reply = m_nam->post(req, body);

    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        const QString err = (reply->error() == QNetworkReply::NoError)
                ? QString() : reply->errorString();
        reply->deleteLater();
        m_sending = false;

        if (err.isEmpty()) {
            if (!m_queue.isEmpty())
                m_queue.removeFirst();
            emit statusMessage(tr("MES 上报成功 · 待发 %1 条").arg(m_queue.size()));
            // 逐条发: 80ms 间隔, 单件节拍 1.5s 时几乎不会积压, 也不会压垮网口
            QTimer::singleShot(80, this, &MesClient::flush);
        } else {
            emit statusMessage(tr("MES 上报失败: %1(30s 后重试, 待发 %2 条)")
                                   .arg(err).arg(m_queue.size()));
        }
    });
#endif
}
