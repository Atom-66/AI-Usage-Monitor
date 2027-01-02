#pragma once

#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QObject>
#include <functional>

namespace aium {

struct HttpResponse {
    int status = 0;
    QByteArray body;
    QJsonDocument json;
    QString error;
    QString contentType;
    int retryAfterSeconds = 0; // parsed Retry-After header on 429/503 responses
    bool ok() const { return error.isEmpty() && status >= 200 && status < 300; }
};

class HttpClient : public QObject {
    Q_OBJECT
public:
    explicit HttpClient(QObject *parent = nullptr);
    using Callback = std::function<void(const HttpResponse &)>;

    void get(const QUrl &url, const QList<QPair<QByteArray, QByteArray>> &headers, int timeoutMs,
             Callback cb);
    void postJson(const QUrl &url, const QList<QPair<QByteArray, QByteArray>> &headers,
                  const QJsonDocument &body, int timeoutMs, Callback cb);
    void postForm(const QUrl &url, const QList<QPair<QByteArray, QByteArray>> &headers,
                  const QByteArray &body, int timeoutMs, Callback cb);

    static QJsonDocument parseJson(const QByteArray &body);

private:
    void finish(class QNetworkReply *reply, Callback cb);
    QNetworkAccessManager m_nam;
};

} // namespace aium
