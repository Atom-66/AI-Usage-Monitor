#include "core/httpclient.h"

#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QtTest>
#include <functional>
#include <memory>

using namespace aium;

namespace {

struct MockRequest {
    QByteArray method;
    QByteArray path;
    QByteArray headers;
    QByteArray body;
};

struct MockResponse {
    int status = 200;
    QByteArray body;
    QByteArray contentType = "application/json";
    QList<QPair<QByteArray, QByteArray>> headers;
    int delayMs = 0;
};

// Minimal local HTTP/1.1 server for deterministic HttpClient tests: no external
// network, fixed responses, records every request it receives.
class MockHttpServer : public QObject {
    Q_OBJECT
public:
    MockHttpServer()
    {
        connect(&m_server, &QTcpServer::newConnection, this, &MockHttpServer::onConnection);
    }
    bool start() { return m_server.listen(QHostAddress::LocalHost, 0); }
    quint16 port() const { return m_server.serverPort(); }
    QUrl url(const QString &path) const
    {
        return QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(port()).arg(path));
    }

    std::function<MockResponse(const MockRequest &)> handler = [](const MockRequest &) {
        return MockResponse{};
    };
    QList<MockRequest> requests;

private:
    void onConnection()
    {
        while (QTcpSocket *sock = m_server.nextPendingConnection()) {
            auto buffer = std::make_shared<QByteArray>();
            auto handled = std::make_shared<bool>(false);
            connect(sock, &QTcpSocket::readyRead, this, [this, sock, buffer, handled]() {
                if (*handled)
                    return;
                buffer->append(sock->readAll());
                const int headerEnd = buffer->indexOf("\r\n\r\n");
                if (headerEnd < 0)
                    return;
                const QByteArray head = buffer->left(headerEnd);
                int contentLength = 0;
                for (const QByteArray &line : head.split('\n')) {
                    const QByteArray trimmed = line.trimmed();
                    if (trimmed.toLower().startsWith("content-length:"))
                        contentLength = trimmed.mid(15).trimmed().toInt();
                }
                if (buffer->size() < headerEnd + 4 + contentLength)
                    return;
                *handled = true;
                MockRequest req;
                const QList<QByteArray> lines = head.split('\n');
                const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
                req.method = first.value(0);
                req.path = first.value(1);
                req.headers = head.toLower();
                req.body = buffer->mid(headerEnd + 4, contentLength);
                requests.append(req);
                const MockResponse resp = handler(req);
                if (resp.delayMs > 0) {
                    QTimer::singleShot(resp.delayMs, sock, [sock, resp]() {
                        if (sock->state() == QAbstractSocket::ConnectedState)
                            sendResponse(sock, resp);
                        else
                            sock->abort();
                    });
                } else {
                    sendResponse(sock, resp);
                }
            });
            connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
        }
    }

    static void sendResponse(QTcpSocket *sock, const MockResponse &resp)
    {
        const QByteArray reason = resp.status == 200   ? "OK"
                                  : resp.status == 201 ? "Created"
                                  : resp.status == 429 ? "Too Many Requests"
                                  : resp.status == 503 ? "Service Unavailable"
                                  : resp.status == 404 ? "Not Found"
                                                       : "Error";
        QByteArray out = "HTTP/1.1 " + QByteArray::number(resp.status) + " " + reason + "\r\n";
        out += "Content-Type: " + resp.contentType + "\r\n";
        out += "Content-Length: " + QByteArray::number(resp.body.size()) + "\r\n";
        for (const auto &h : resp.headers)
            out += h.first + ": " + h.second + "\r\n";
        out += "Connection: close\r\n\r\n";
        out += resp.body;
        sock->write(out);
        sock->flush();
        sock->disconnectFromHost();
    }

    QTcpServer m_server;
};

struct Result {
    bool done = false;
    HttpResponse response;
};

} // namespace

class TestHttpClient : public QObject {
    Q_OBJECT
private slots:
    void getJsonSuccessMapsBodyAndHeaders()
    {
        MockHttpServer server;
        QVERIFY(server.start());
        server.handler = [](const MockRequest &) {
            MockResponse r;
            r.status = 200;
            r.body = R"({"ok":true,"value":42})";
            return r;
        };
        HttpClient client;
        Result result;
        client.get(server.url("/v1/usage?days=7"),
                   {{"Authorization", "Bearer token-123"}, {"X-Test", "abc"}}, 3000,
                   [&result](const HttpResponse &resp) {
                       result.response = resp;
                       result.done = true;
                   });
        QTRY_VERIFY_WITH_TIMEOUT(result.done, 4000);
        QCOMPARE(result.response.status, 200);
        QVERIFY(result.response.ok());
        QVERIFY(result.response.error.isEmpty());
        QCOMPARE(result.response.retryAfterSeconds, 0);
        QCOMPARE(result.response.json.object().value("value").toInt(), 42);
        QVERIFY(result.response.contentType.contains("application/json"));
        QCOMPARE(server.requests.size(), 1);
        const MockRequest &req = server.requests.first();
        QCOMPARE(req.method, QByteArray("GET"));
        QCOMPARE(req.path, QByteArray("/v1/usage?days=7"));
        QVERIFY(req.headers.contains("authorization: bearer token-123"));
        QVERIFY(req.headers.contains("x-test: abc"));
        QVERIFY(req.headers.contains("user-agent: ai-usage-monitor/"));
    }

    void httpErrorStatusesAreMappedWithRetryAfter()
    {
        MockHttpServer server;
        QVERIFY(server.start());

        // 429 + Retry-After: not a transport error; providers inspect status/retryAfter.
        server.handler = [](const MockRequest &) {
            MockResponse r;
            r.status = 429;
            r.body = R"({"error":"rate limited"})";
            r.headers.append(qMakePair(QByteArray("Retry-After"), QByteArray("7")));
            return r;
        };
        HttpClient client;
        Result result;
        client.get(server.url("/limited"), {}, 3000, [&result](const HttpResponse &resp) {
            result.response = resp;
            result.done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(result.done, 4000);
        QCOMPARE(result.response.status, 429);
        QVERIFY(!result.response.ok());
        QVERIFY(result.response.error.isEmpty());
        QCOMPARE(result.response.retryAfterSeconds, 7);
        QCOMPARE(result.response.json.object().value("error").toString(), QString("rate limited"));

        // 503 with huge Retry-After is capped at 24 h; 404 has no Retry-After.
        server.handler = [](const MockRequest &) {
            MockResponse r;
            r.status = 503;
            r.body = "unavailable";
            r.headers.append(qMakePair(QByteArray("Retry-After"), QByteArray("999999")));
            return r;
        };
        result = Result{};
        HttpClient client2;
        client2.get(server.url("/busy"), {}, 3000, [&result](const HttpResponse &resp) {
            result.response = resp;
            result.done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(result.done, 4000);
        QCOMPARE(result.response.status, 503);
        QVERIFY(!result.response.ok());
        QCOMPARE(result.response.retryAfterSeconds, 86400);
        QCOMPARE(result.response.body, QByteArray("unavailable"));

        server.handler = [](const MockRequest &) {
            MockResponse r;
            r.status = 404;
            r.body = R"({"missing":true})";
            return r;
        };
        result = Result{};
        HttpClient client3;
        client3.get(server.url("/missing"), {}, 3000, [&result](const HttpResponse &resp) {
            result.response = resp;
            result.done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(result.done, 4000);
        QCOMPARE(result.response.status, 404);
        QVERIFY(!result.response.ok());
        QCOMPARE(result.response.retryAfterSeconds, 0);
    }

    void retryAfterParsingUsesInjectedClock()
    {
        const QDateTime now(QDate(2027, 1, 10), QTime(12, 0), QTimeZone::UTC);
        QCOMPARE(HttpClient::parseRetryAfterSeconds("", now), 0);
        QCOMPARE(HttpClient::parseRetryAfterSeconds("7", now), 7);
        QCOMPARE(HttpClient::parseRetryAfterSeconds(" 120 ", now), 120);
        QCOMPARE(HttpClient::parseRetryAfterSeconds("0", now), 0);
        QCOMPARE(HttpClient::parseRetryAfterSeconds("-5", now), 0);
        QCOMPARE(HttpClient::parseRetryAfterSeconds("garbage", now), 0);
        QCOMPARE(HttpClient::parseRetryAfterSeconds("999999", now), 86400);
        // HTTP-date forms: deterministic because "now" is fixed (no wall-clock dependency).
        QCOMPARE(HttpClient::parseRetryAfterSeconds("Sun, 10 Jan 2027 12:05:00 GMT", now), 300);
        QCOMPARE(HttpClient::parseRetryAfterSeconds("Sun, 10 Jan 2027 12:00:00 GMT", now), 0);
        QCOMPARE(HttpClient::parseRetryAfterSeconds("Sat, 09 Jan 2027 12:00:00 GMT", now), 0);
        QCOMPARE(HttpClient::parseRetryAfterSeconds("Wed, 13 Jan 2027 12:00:00 GMT", now), 86400);
        QCOMPARE(HttpClient::parseRetryAfterSeconds("Sun, 10 Jan 2027 14:00:00 +0100", now), 3600);
    }

    void timeoutAndConnectionErrorsMapToErrorResponse()
    {
        // Server accepts the connection but never answers before the timeout fires.
        MockHttpServer slow;
        QVERIFY(slow.start());
        slow.handler = [](const MockRequest &) {
            MockResponse r;
            r.delayMs = 2000;
            return r;
        };
        HttpClient client;
        Result result;
        QElapsedTimer elapsed;
        elapsed.start();
        client.get(slow.url("/slow"), {}, 150, [&result](const HttpResponse &resp) {
            result.response = resp;
            result.done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(result.done, 2500);
        QVERIFY(elapsed.elapsed() < 1800);
        QCOMPARE(result.response.status, 0);
        QVERIFY(!result.response.ok());
        QVERIFY(!result.response.error.isEmpty());

        // Connection refused: reserve then release a port so nothing listens there.
        quint16 closedPort = 0;
        {
            QTcpServer probe;
            QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
            closedPort = probe.serverPort();
        }
        Result refused;
        HttpClient client2;
        client2.get(QUrl(QStringLiteral("http://127.0.0.1:%1/nope").arg(closedPort)), {}, 2000,
                    [&refused](const HttpResponse &resp) {
                        refused.response = resp;
                        refused.done = true;
                    });
        QTRY_VERIFY_WITH_TIMEOUT(refused.done, 4000);
        QCOMPARE(refused.response.status, 0);
        QVERIFY(!refused.response.ok());
        QVERIFY(!refused.response.error.isEmpty());
    }

    void postJsonAndFormSendExpectedBodyAndContentType()
    {
        MockHttpServer server;
        QVERIFY(server.start());
        server.handler = [](const MockRequest &) {
            MockResponse r;
            r.status = 200;
            r.body = R"({"stored":true})";
            return r;
        };

        HttpClient client;
        Result jsonResult;
        const QJsonDocument body = QJsonDocument(QJsonObject{{"client_id", "abc"}, {"scope", "read"}});
        client.postJson(server.url("/device/code"), {{"X-Custom", "1"}}, body, 3000,
                        [&jsonResult](const HttpResponse &resp) {
                            jsonResult.response = resp;
                            jsonResult.done = true;
                        });
        QTRY_VERIFY_WITH_TIMEOUT(jsonResult.done, 4000);
        QVERIFY(jsonResult.response.ok());
        QCOMPARE(jsonResult.response.json.object().value("stored").toBool(), true);
        QCOMPARE(server.requests.size(), 1);
        QCOMPARE(server.requests[0].method, QByteArray("POST"));
        QCOMPARE(server.requests[0].path, QByteArray("/device/code"));
        QVERIFY(server.requests[0].headers.contains("content-type: application/json"));
        QVERIFY(server.requests[0].headers.contains("x-custom: 1"));
        QCOMPARE(QJsonDocument::fromJson(server.requests[0].body).object().value("client_id").toString(),
                 QString("abc"));

        Result formResult;
        HttpClient client2;
        client2.postForm(server.url("/token"), {{"Accept", "application/json"}},
                         QByteArray("grant_type=device_code&code=xyz"), 3000,
                         [&formResult](const HttpResponse &resp) {
                             formResult.response = resp;
                             formResult.done = true;
                         });
        QTRY_VERIFY_WITH_TIMEOUT(formResult.done, 4000);
        QVERIFY(formResult.response.ok());
        QCOMPARE(server.requests.size(), 2);
        QCOMPARE(server.requests[1].method, QByteArray("POST"));
        QCOMPARE(server.requests[1].path, QByteArray("/token"));
        QVERIFY(server.requests[1].headers.contains("content-type: application/x-www-form-urlencoded"));
        QCOMPARE(server.requests[1].body, QByteArray("grant_type=device_code&code=xyz"));
    }

    void invalidJsonBodyKeepsSuccessStatusAndParsesEmpty()
    {
        MockHttpServer server;
        QVERIFY(server.start());
        server.handler = [](const MockRequest &) {
            MockResponse r;
            r.status = 200;
            r.contentType = "text/plain";
            r.body = "not json at all";
            return r;
        };
        HttpClient client;
        Result result;
        client.get(server.url("/text"), {}, 3000, [&result](const HttpResponse &resp) {
            result.response = resp;
            result.done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(result.done, 4000);
        QVERIFY(result.response.ok());
        QCOMPARE(result.response.body, QByteArray("not json at all"));
        QVERIFY(!result.response.json.isObject());
        QVERIFY(HttpClient::parseJson("{bad").isNull());
    }
};

QTEST_MAIN(TestHttpClient)
#include "test_httpclient.moc"
