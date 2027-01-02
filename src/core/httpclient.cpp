#include "core/httpclient.h"

#include <QDateTime>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimer>

namespace aium {

HttpClient::HttpClient(QObject *parent) : QObject(parent)
{
    connect(&m_nam, &QNetworkAccessManager::finished, this, [](QNetworkReply *r) {
        // replies are handled per-request via lambdas; this slot satisfies Qt's finished signal
        Q_UNUSED(r)
    });
}

QJsonDocument HttpClient::parseJson(const QByteArray &body)
{
    return QJsonDocument::fromJson(body);
}

int HttpClient::parseRetryAfterSeconds(const QByteArray &value, const QDateTime &nowUtc)
{
    const QByteArray trimmed = value.trimmed();
    if (trimmed.isEmpty())
        return 0;
    bool ok = false;
    const int secs = trimmed.toInt(&ok);
    if (ok)
        return secs > 0 ? static_cast<int>(qMin<qint64>(secs, 86400)) : 0;
    QDateTime when = QDateTime::fromString(QString::fromLatin1(trimmed), Qt::RFC2822Date);
    if (!when.isValid()) {
        // Standard HTTP-dates end with "GMT" (IMF-fixdate), which Qt's RFC 2822 parser
        // rejects; rewrite the zone to a numeric offset and parse again.
        QString numeric = QString::fromLatin1(trimmed);
        static const QRegularExpression zoneSuffix(QStringLiteral("\\s+(?:GMT|UTC)$"),
                                                   QRegularExpression::CaseInsensitiveOption);
        if (numeric.contains(zoneSuffix)) {
            numeric.replace(zoneSuffix, QStringLiteral(" +0000"));
            when = QDateTime::fromString(numeric, Qt::RFC2822Date);
        }
    }
    if (when.isValid()) {
        const qint64 diff = nowUtc.toUTC().secsTo(when.toUTC());
        if (diff > 0)
            return static_cast<int>(qMin<qint64>(diff, 86400));
    }
    return 0;
}

void HttpClient::finish(QNetworkReply *reply, Callback cb)
{
    HttpResponse resp;
    resp.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    resp.contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString();
    resp.body = reply->readAll();
    if (reply->error() != QNetworkReply::NoError && resp.status == 0)
        resp.error = reply->errorString();
    resp.retryAfterSeconds = parseRetryAfterSeconds(reply->rawHeader("Retry-After"));
    resp.json = parseJson(resp.body);
    reply->deleteLater();
    if (cb)
        cb(resp);
}

void HttpClient::get(const QUrl &url, const QList<QPair<QByteArray, QByteArray>> &headers,
                     int timeoutMs, Callback cb)
{
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AI-Usage-Monitor/" AIUM_VERSION));
    for (const auto &h : headers)
        req.setRawHeader(h.first, h.second);
    QNetworkReply *reply = m_nam.get(req);
    QTimer *timer = new QTimer(reply);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, reply, [reply]() {
        if (reply->isRunning())
            reply->abort();
    });
    timer->start(timeoutMs);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb, timer]() {
        timer->stop();
        finish(reply, cb);
    });
}

void HttpClient::postJson(const QUrl &url, const QList<QPair<QByteArray, QByteArray>> &headers,
                          const QJsonDocument &body, int timeoutMs, Callback cb)
{
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AI-Usage-Monitor/" AIUM_VERSION));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    for (const auto &h : headers)
        req.setRawHeader(h.first, h.second);
    QNetworkReply *reply = m_nam.post(req, body.toJson(QJsonDocument::Compact));
    QTimer *timer = new QTimer(reply);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, reply, [reply]() {
        if (reply->isRunning())
            reply->abort();
    });
    timer->start(timeoutMs);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb, timer]() {
        timer->stop();
        finish(reply, cb);
    });
}

void HttpClient::postForm(const QUrl &url, const QList<QPair<QByteArray, QByteArray>> &headers,
                          const QByteArray &body, int timeoutMs, Callback cb)
{
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AI-Usage-Monitor/" AIUM_VERSION));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    for (const auto &h : headers)
        req.setRawHeader(h.first, h.second);
    QNetworkReply *reply = m_nam.post(req, body);
    QTimer *timer = new QTimer(reply);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, reply, [reply]() {
        if (reply->isRunning())
            reply->abort();
    });
    timer->start(timeoutMs);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb, timer]() {
        timer->stop();
        finish(reply, cb);
    });
}

} // namespace aium
