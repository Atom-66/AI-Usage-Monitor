#include "providers/providers.h"
#include "providers/helpers.h"
#include "providers/localstats.h"
#include "core/detection.h"
#include "core/codexauth.h"
#include "core/secretstore.h"
#include "core/urlpolicy.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSharedPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QEventLoop>
#include <QTimer>
#include <QUrl>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QTimeZone>
#include <QtTest>

using namespace aium;

static QJsonDocument jd(const char *s) { return QJsonDocument::fromJson(QByteArray(s)); }

namespace {
QString testB64url(const QByteArray &data)
{
    return QString::fromLatin1(data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

QString testJwt(const QJsonObject &claims)
{
    const QJsonObject header{{"alg", "none"}, {"typ", "JWT"}};
    return testB64url(QJsonDocument(header).toJson(QJsonDocument::Compact)) + "."
           + testB64url(QJsonDocument(claims).toJson(QJsonDocument::Compact)) + ".sig";
}

QString testIdToken(qint64 exp, const QString &email, const QString &plan, const QString &account)
{
    return testJwt(QJsonObject{
        {"email", email},
        {"exp", exp},
        {"https://api.openai.com/auth", QJsonObject{
                                            {"chatgpt_plan_type", plan},
                                            {"chatgpt_account_id", account},
                                        }},
    });
}

struct MockReply {
    int status = 200;
    QByteArray body;
    QByteArray contentType = "application/json";
};

class MockHttpServer {
public:
    QTcpServer server;
    std::function<MockReply(const QByteArray &method, const QByteArray &target,
                            const QByteArray &headers, const QByteArray &body)> handler;
    QList<QByteArray> methods;
    QList<QByteArray> targets;
    QList<QByteArray> bodies;

    bool start()
    {
        if (!server.listen(QHostAddress::LocalHost, 0))
            return false;
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this]() {
            while (QTcpSocket *sock = server.nextPendingConnection()) {
                auto buffer = QSharedPointer<QByteArray>::create();
                QObject::connect(sock, &QTcpSocket::readyRead, &server, [this, sock, buffer]() {
                    buffer->append(sock->readAll());
                    const int headerEnd = buffer->indexOf("\r\n\r\n");
                    if (headerEnd < 0)
                        return;
                    const QByteArray headers = buffer->left(headerEnd);
                    int contentLength = 0;
                    for (const QByteArray &line : headers.split('\n')) {
                        if (line.toLower().startsWith("content-length:"))
                            contentLength = line.mid(15).trimmed().toInt();
                    }
                    const QByteArray body = buffer->mid(headerEnd + 4);
                    if (body.size() < contentLength)
                        return;
                    const int firstSpace = headers.indexOf(' ');
                    const int secondSpace = headers.indexOf(' ', firstSpace + 1);
                    const QByteArray method = headers.left(firstSpace);
                    const QByteArray target = headers.mid(firstSpace + 1, secondSpace - firstSpace - 1);
                    const QByteArray completeBody = body.left(contentLength);
                    methods.append(method);
                    targets.append(target);
                    bodies.append(completeBody);
                    MockReply reply;
                    if (handler)
                        reply = handler(method, target, headers, completeBody);
                    const QByteArray reason = reply.status == 200 ? "OK"
                                             : reply.status == 400 ? "Bad Request"
                                             : reply.status == 401 ? "Unauthorized"
                                             : reply.status == 403 ? "Forbidden"
                                             : reply.status == 429 ? "Too Many Requests"
                                             : reply.status == 503 ? "Service Unavailable"
                                                                   : "Error";
                    QByteArray response = "HTTP/1.1 " + QByteArray::number(reply.status) + " " + reason
                                          + "\r\nContent-Type: " + reply.contentType
                                          + "\r\nContent-Length: " + QByteArray::number(reply.body.size())
                                          + "\r\nConnection: close\r\n\r\n" + reply.body;
                    sock->write(response);
                    sock->disconnectFromHost();
                });
                QObject::connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            }
        });
        return true;
    }

    QString baseUrl() const { return QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()); }
};

ProviderSnapshot runFetch(Provider &provider, int timeoutMs = 5000)
{
    ProviderSnapshot out;
    bool called = false;
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    provider.fetch([&](const ProviderSnapshot &s) {
        out = s;
        called = true;
        loop.quit();
    });
    if (!called) {
        timeout.start(timeoutMs);
        loop.exec();
    }
    return out;
}

QJsonObject writeCliAuth(const QString &path, const QString &access, const QString &refresh,
                         const QString &idToken, const QString &accountId = QStringLiteral("acct-cli"))
{
    QJsonObject tokens{
        {"id_token", idToken},
        {"access_token", access},
        {"refresh_token", refresh},
        {"account_id", accountId},
        {"oauth_provenance", QJsonObject{{"issuer", "https://auth.openai.com"},
                                         {"client_id", "app_EMoamEEZ73f0CkXaXp7hrann"}}},
    };
    QJsonObject doc{
        {"auth_mode", "chatgpt"},
        {"OPENAI_API_KEY", QJsonValue::Null},
        {"tokens", tokens},
        {"last_refresh", "2027-01-01T00:00:00.000Z"},
        {"agent_identity", QJsonObject{{"opaque", "preserve-me"}}},
    };
    QString err;
    if (!CodexAuth::writeAuthFileAtomic(path, doc, &err))
        return {};
    return doc;
}

QJsonObject codexUsageJson()
{
    const qint64 reset = QDateTime::currentSecsSinceEpoch() + 3600;
    return QJsonObject{
        {"plan_type", "plus"},
        {"email", "user@example.com"},
        {"rate_limit", QJsonObject{
                           {"primary_window", QJsonObject{{"used_percent", 23.0},
                                                           {"limit_window_seconds", 18000},
                                                           {"reset_at", double(reset)}}},
                           {"secondary_window", QJsonObject{{"used_percent", 51.0},
                                                             {"limit_window_seconds", 604800},
                                                             {"reset_at", double(reset + 86400)}}},
                       }},
        {"credits", QJsonObject{{"has_credits", true}, {"balance", "3.50"}}},
        {"rate_limit_reset_credits", QJsonObject{{"available_count", "2"}}},
    };
}
struct EnvVar {
    QByteArray name;
    QByteArray old;
    bool had = false;
    explicit EnvVar(const char *n) : name(n)
    {
        had = qEnvironmentVariableIsSet(n);
        old = qgetenv(n);
    }
    ~EnvVar()
    {
        if (had)
            qputenv(name.constData(), old);
        else
            qunsetenv(name.constData());
    }
};

// Hide any host KWallet / secret-tool installation so tests exercise the
// in-memory fallback or an explicitly provided fake backend only.
struct IsolatedSecrets {
    EnvVar pathEnv{"PATH"};
    EnvVar busEnv{"DBUS_SESSION_BUS_ADDRESS"};
    QTemporaryDir emptyBin;
    IsolatedSecrets()
    {
        qputenv("PATH", emptyBin.path().toUtf8());
        qputenv("DBUS_SESSION_BUS_ADDRESS", ("unix:path=" + emptyBin.filePath("no-bus")).toUtf8());
        QDBusConnection::disconnectFromBus("session");
    }
};

class MockHttp : public QObject {
public:
    struct Request {
        QByteArray method;
        QString path;
        QMap<QString, QString> headers;
        QByteArray body;
        QMap<QString, QString> form;
    };
    struct Response {
        int status = 200;
        QByteArray body = "{}";
        QByteArray contentType = "application/json";
    };
    explicit MockHttp(QObject *parent = nullptr) : QObject(parent)
    {
        connect(&m_server, &QTcpServer::newConnection, this, [this]() {
            while (m_server.hasPendingConnections()) {
                QTcpSocket *sock = m_server.nextPendingConnection();
                connect(sock, &QTcpSocket::readyRead, this, [this, sock]() { onRead(sock); });
                connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            }
        });
    }
    bool start() { return m_server.listen(QHostAddress::LocalHost, 0); }
    QString url(const QString &path) const
    {
        return QStringLiteral("http://127.0.0.1:%1%2").arg(m_server.serverPort()).arg(path);
    }
    std::function<Response(const Request &)> handler;
    QList<Request> requests;

private:
    void onRead(QTcpSocket *sock)
    {
        if (sock->property("aium_done").toBool()) {
            sock->readAll();
            return;
        }
        QByteArray buf = sock->property("aium_buf").toByteArray();
        buf.append(sock->readAll());
        sock->setProperty("aium_buf", buf);
        const int hdrEnd = buf.indexOf("\r\n\r\n");
        if (hdrEnd < 0)
            return;
        const QByteArray head = buf.left(hdrEnd);
        const QList<QByteArray> lines = head.split('\n');
        Request req;
        const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
        req.method = first.value(0);
        const QByteArray target = first.value(1);
        const int qpos = target.indexOf('?');
        req.path = QString::fromUtf8(qpos >= 0 ? target.left(qpos) : target);
        int contentLen = 0;
        for (int i = 1; i < lines.size(); ++i) {
            const QByteArray line = lines.at(i).trimmed();
            const int colon = line.indexOf(':');
            if (colon > 0) {
                const QString name = QString::fromLatin1(line.left(colon).trimmed()).toLower();
                const QString val = QString::fromLatin1(line.mid(colon + 1).trimmed());
                req.headers.insert(name, val);
                if (name == QLatin1String("content-length"))
                    contentLen = val.toInt();
            }
        }
        const QByteArray allBody = buf.mid(hdrEnd + 4);
        if (allBody.size() < contentLen)
            return;
        req.body = allBody.left(contentLen);
        for (const QByteArray &part : req.body.split('&')) {
            if (part.isEmpty())
                continue;
            const int eq = part.indexOf('=');
            const QString k = QUrl::fromPercentEncoding(eq >= 0 ? part.left(eq) : part);
            const QString v = QUrl::fromPercentEncoding(eq >= 0 ? part.mid(eq + 1) : QByteArray());
            req.form.insert(k, v);
        }
        sock->setProperty("aium_done", true);
        requests.append(req);
        const Response resp = handler ? handler(req) : Response{};
        const char *statusText = resp.status == 200 ? "OK"
                                : resp.status == 400 ? "Bad Request"
                                : resp.status == 401 ? "Unauthorized"
                                : resp.status == 403 ? "Forbidden"
                                : resp.status == 404 ? "Not Found"
                                                     : "Error";
        const QByteArray out = "HTTP/1.1 " + QByteArray::number(resp.status) + " " + statusText
                               + "\r\nContent-Type: " + resp.contentType
                               + "\r\nContent-Length: " + QByteArray::number(resp.body.size())
                               + "\r\nConnection: close\r\n\r\n" + resp.body;
        sock->write(out);
        sock->disconnectFromHost();
    }
    QTcpServer m_server;
};

MockHttp::Response mockJson(int status, const QByteArray &body)
{
    MockHttp::Response r;
    r.status = status;
    r.body = body;
    return r;
}

bool makeOpenCodeDb(const QString &dataHome, const QList<QPair<QString, QString>> &creds)
{
    QDir().mkpath(dataHome + "/opencode");
    const QString path = dataHome + "/opencode/opencode.db";
    QFile::remove(path);
    const QString conn = QStringLiteral("aium_test_oc_db");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", conn);
        db.setDatabaseName(path);
        if (!db.open())
            return false;
        QSqlQuery q(db);
        if (!q.exec("CREATE TABLE credential (id text PRIMARY KEY, integration_id text, label text NOT NULL, "
                    "value text NOT NULL, connector_id text, method_id text, active integer, "
                    "time_created integer NOT NULL, time_updated integer NOT NULL)"))
            return false;
        int i = 0;
        for (const auto &c : creds) {
            QSqlQuery ins(db);
            ins.prepare("INSERT INTO credential (id, integration_id, label, value, active, time_created, time_updated) "
                        "VALUES (?, ?, '', ?, 1, ?, ?)");
            ins.addBindValue(QStringLiteral("cred_%1").arg(i));
            ins.addBindValue(c.first);
            ins.addBindValue(c.second);
            ins.addBindValue(qint64(1700000000000LL + i));
            ins.addBindValue(qint64(1700000000000LL + i));
            if (!ins.exec())
                return false;
            ++i;
        }
        db.close();
    }
    QSqlDatabase::removeDatabase(conn);
    return true;
}

bool makeLocalStatsDb(const QString &path)
{
    QFile::remove(path);
    const QString conn = QStringLiteral("aium_test_local_stats");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", conn);
        db.setDatabaseName(path);
        if (!db.open())
            return false;
        QSqlQuery q(db);
        if (!q.exec("CREATE TABLE session_v2 (model text, tokens_input integer, tokens_output integer, "
                    "tokens_cache_read integer, tokens_reasoning integer, cost real, time_created integer)"))
            return false;
        if (!q.exec("INSERT INTO session_v2 VALUES ('{\"id\":\"gpt-test\"}', 1000, 200, 50, 10, 0.5, 1797930000000)"))
            return false;
        db.close();
    }
    QSqlDatabase::removeDatabase(conn);
    return true;
}

QString jwtWithExp(qint64 expSecs)
{
    auto b64 = [](const QByteArray &b) {
        return QString::fromLatin1(b.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    };
    const QByteArray header = QJsonDocument(QJsonObject{{"alg", "none"}, {"typ", "JWT"}})
                                  .toJson(QJsonDocument::Compact);
    const QByteArray payload = QJsonDocument(QJsonObject{{"exp", double(expSecs)}, {"sub", "test"}})
                                   .toJson(QJsonDocument::Compact);
    return b64(header) + "." + b64(payload) + ".sig";
}

const QByteArray kOpenCodeUsage = R"({"usage":{
    "rolling":{"status":"ok","percent":17,"resetsAt":"2026-12-22T08:06:42.000Z"},
    "weekly":{"status":"rate-limited","percent":100,"resetsAt":"2026-12-28T00:00:00.000Z"},
    "monthly":{"status":"ok","percent":30,"resetsAt":"2027-01-17T14:50:44.000Z"}}})";

const QByteArray kCodexUsage = R"({"plan_type":"plus","email":"user@example.com",
    "rate_limit":{"primary_window":{"used_percent":12,"limit_window_seconds":18000,"reset_at":1797930000},
                  "secondary_window":{"used_percent":45,"limit_window_seconds":604800,"reset_at":1798500000}},
    "credits":{"has_credits":true,"balance":3.5},"rate_limit_reset_credits":{"available_count":2}})";

bool writeFile(const QString &path, const QByteArray &data, QFileDevice::Permissions perms = QFileDevice::ReadOwner | QFileDevice::WriteOwner)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(data);
    f.close();
    return QFile::setPermissions(path, perms);
}

QByteArray bearerOf(const MockHttp::Request &r)
{
    return r.headers.value("authorization").toUtf8();
}
} // namespace

class MockKWallet : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.KWallet")
public:
    int openResult = 1;
    bool present = true;
    bool removeSucceeds = true;
    QStringList calls;

public slots:
    int openWallet(const QString &wallet, qlonglong wId, const QString &appId)
    {
        Q_UNUSED(wId)
        calls.append(QStringLiteral("openWallet:%1:%2").arg(wallet, appId));
        return openResult;
    }
    bool hasFolder(int handle, const QString &folder, const QString &appId)
    {
        Q_UNUSED(handle)
        calls.append(QStringLiteral("hasFolder:%1:%2").arg(folder, appId));
        return true;
    }
    bool hasEntry(int handle, const QString &folder, const QString &key, const QString &appId)
    {
        Q_UNUSED(handle)
        calls.append(QStringLiteral("hasEntry:%1:%2:%3").arg(folder, key, appId));
        return present;
    }
    bool removeEntry(int handle, const QString &folder, const QString &key, const QString &appId)
    {
        Q_UNUSED(handle)
        calls.append(QStringLiteral("removeEntry:%1:%2:%3").arg(folder, key, appId));
        if (!removeSucceeds || !present)
            return false;
        present = false;
        return true;
    }
    QString readPassword(int handle, const QString &folder, const QString &key, const QString &appId)
    {
        Q_UNUSED(handle) Q_UNUSED(folder) Q_UNUSED(key) Q_UNUSED(appId)
        return {};
    }
};

struct PrivateBus {
    QProcess daemon;
    QString address;
    QDBusConnection conn = QDBusConnection(QString());
    bool start()
    {
        daemon.start(QStringLiteral("dbus-daemon"),
                     {QStringLiteral("--session"), QStringLiteral("--nofork"), QStringLiteral("--print-address")});
        if (!daemon.waitForStarted(3000))
            return false;
        QByteArray out;
        for (int i = 0; i < 50 && !out.contains('\n'); ++i) {
            if (daemon.waitForReadyRead(200))
                out += daemon.readAllStandardOutput();
        }
        address = QString::fromUtf8(out).trimmed();
        if (address.isEmpty())
            return false;
        conn = QDBusConnection::connectToBus(address, QStringLiteral("aium-testbus"));
        return conn.isConnected();
    }
    ~PrivateBus()
    {
        if (conn.isConnected())
            QDBusConnection::disconnectFromBus(QStringLiteral("aium-testbus"));
        daemon.terminate();
        if (!daemon.waitForFinished(2000))
            daemon.kill();
    }
};

class TestProviders : public QObject {
    Q_OBJECT
private slots:
    void secretStoreRemoveKWalletBackends()
    {
        QTemporaryDir files;
        QVERIFY(files.isValid());
        PrivateBus bus;
        QVERIFY2(bus.start(), qPrintable(QString::fromUtf8(bus.daemon.readAllStandardError())));
        const QString emptyBin = files.filePath("emptybin");
        QVERIFY(QDir().mkpath(emptyBin));
        EnvVar pathEnv("PATH");
        qputenv("PATH", emptyBin.toUtf8());

        EnvVar busEnv("DBUS_SESSION_BUS_ADDRESS");
        qputenv("DBUS_SESSION_BUS_ADDRESS", bus.address.toUtf8());
        QDBusConnection::disconnectFromBus("session");
        QVERIFY2(QDBusConnection::sessionBus().isConnected(), "private test bus not reachable");

        MockKWallet wallet6;
        QDBusConnection session = QDBusConnection::sessionBus();
        QVERIFY(session.registerService("org.kde.kwalletd6"));
        QVERIFY(session.registerObject("/modules/kwalletd6", &wallet6, QDBusConnection::ExportAllSlots));
        SecretStore store;
        QString err;

        // KWallet 6: confirmed removal.
        QVERIFY2(store.remove("k6-key", &err), qPrintable(err));
        QVERIFY2(wallet6.calls.contains("removeEntry:ai-usage-monitor:aium:k6-key:ai-usage-monitor"),
                 qPrintable(wallet6.calls.join("|")));
        QVERIFY(!wallet6.present);

        // Removing a missing entry is an idempotent success and does not call removeEntry.
        QVERIFY2(store.remove("k6-key", &err), qPrintable(err));
        QCOMPARE(wallet6.calls.count("removeEntry:ai-usage-monitor:aium:k6-key:ai-usage-monitor"), 1);

        // removeEntry returning false while the entry remains is reported as an error.
        wallet6.present = true;
        wallet6.removeSucceeds = false;
        err.clear();
        QVERIFY(!store.remove("k6-key", &err));
        QVERIFY2(err.contains("removeEntry"), qPrintable(err));

        // KWallet refusing to open the wallet is reported as an error.
        wallet6.openResult = -1;
        wallet6.removeSucceeds = true;
        err.clear();
        QVERIFY(!store.remove("k6-key", &err));
        QVERIFY2(err.contains("org.kde.kwalletd6"), qPrintable(err));

        session.unregisterObject("/modules/kwalletd6");
        session.unregisterService("org.kde.kwalletd6");

        // KWallet 5 is handled the same way.
        MockKWallet wallet5;
        QVERIFY(session.registerService("org.kde.kwalletd5"));
        QVERIFY(session.registerObject("/modules/kwalletd5", &wallet5, QDBusConnection::ExportAllSlots));
        err.clear();
        QVERIFY2(store.remove("k5-key", &err), qPrintable(err));
        QVERIFY(wallet5.calls.contains("removeEntry:ai-usage-monitor:aium:k5-key:ai-usage-monitor"));
        QVERIFY(!wallet5.present);

        wallet5.present = true;
        wallet5.removeSucceeds = false;
        err.clear();
        QVERIFY(!store.remove("k5-key", &err));
        QVERIFY2(err.contains("org.kde.kwalletd5"), qPrintable(err));

        session.unregisterObject("/modules/kwalletd5");
        session.unregisterService("org.kde.kwalletd5");
        QDBusConnection::disconnectFromBus("session");
    }

    void serviceUrlPolicyAllowsHttpsAndLocalHttpOnly()
    {
        QVERIFY(serviceUrlAllowed(QStringLiteral("https://opencode.ai/console")));
        QVERIFY(serviceUrlAllowed(QStringLiteral("https://example.com")));
        QVERIFY(serviceUrlAllowed(QStringLiteral("http://127.0.0.1:8080/console")));
        QVERIFY(serviceUrlAllowed(QStringLiteral("http://localhost:3000")));
        QVERIFY(serviceUrlAllowed(QStringLiteral("http://10.0.0.5")));
        QVERIFY(serviceUrlAllowed(QStringLiteral("http://192.168.1.20:9000")));
        QVERIFY(serviceUrlAllowed(QStringLiteral("http://172.16.0.1")));
        QVERIFY(serviceUrlAllowed(QStringLiteral("http://172.31.255.254")));
        QVERIFY(serviceUrlAllowed(QStringLiteral("http://[::1]:8080")));
        QVERIFY(serviceUrlAllowed(QStringLiteral("http://[fd12:3456::1]:8080")));
        QVERIFY(!serviceUrlAllowed(QStringLiteral("http://example.com")));
        QVERIFY(!serviceUrlAllowed(QStringLiteral("http://example.com/console")));
        QVERIFY(!serviceUrlAllowed(QStringLiteral("http://172.32.0.1")));
        QVERIFY(!serviceUrlAllowed(QStringLiteral("http://8.8.8.8")));
        QVERIFY(!serviceUrlAllowed(QStringLiteral("ftp://example.com")));
        QVERIFY(!serviceUrlAllowed(QStringLiteral("file:///etc/passwd")));
        QVERIFY(!serviceUrlAllowed(QStringLiteral("https://user:pass@example.com/console")));
        QVERIFY(!serviceUrlAllowed(QStringLiteral("http://user@127.0.0.1:8080")));
        QVERIFY(!serviceUrlAllowed(QStringLiteral("https:///no-host")));
        QVERIFY(!serviceUrlAllowed(QString()));

        const QUrl console(QStringLiteral("http://127.0.0.1:8080/console"));
        QVERIFY(sameServiceOrigin(console, QUrl(QStringLiteral("http://127.0.0.1:8080/console/device?user_code=x"))));
        QVERIFY(!sameServiceOrigin(console, QUrl(QStringLiteral("http://127.0.0.1:9999/console/device"))));
        QVERIFY(!sameServiceOrigin(console, QUrl(QStringLiteral("https://127.0.0.1:8080/console/device"))));
        QVERIFY(!sameServiceOrigin(console, QUrl(QStringLiteral("http://evil.example/console/device"))));
        QVERIFY(!sameServiceOrigin(QUrl(QStringLiteral("https://opencode.ai/console")),
                                   QUrl(QStringLiteral("http://opencode.ai/console/device"))));
        QVERIFY(sameServiceOrigin(QUrl(QStringLiteral("https://opencode.ai/console")),
                                  QUrl(QStringLiteral("https://opencode.ai/console/device"))));
    }

    void openCodeRejectsInsecureEndpointsWithoutRequests()
    {
        EnvVar e1("OPENCODE_GO_API_KEY");
        EnvVar e2("OPENCODE_API_KEY");
        qputenv("OPENCODE_GO_API_KEY", "");
        qputenv("OPENCODE_API_KEY", "");
        QTemporaryDir files;
        QVERIFY(files.isValid());
        EnvVar dataDirEnv("AIUM_DATA_DIR");
        qputenv("AIUM_DATA_DIR", files.filePath("data").toUtf8());
        IsolatedSecrets isolated;

        SecretStore secrets;
        const QString key = QStringLiteral("aium-test-oc-insecure-url");
        const QJsonObject tokenSet{
            {"type", "oauth"},
            {"access_token", "secret-access-token"},
            {"refresh_token", "secret-refresh-token"},
            {"expires_at", double(QDateTime::currentMSecsSinceEpoch() - 1000)},
        };
        QString err;
        QVERIFY2(secrets.set(key, QString::fromUtf8(QJsonDocument(tokenSet).toJson(QJsonDocument::Compact)), &err),
                 qPrintable(err));

        MockHttpServer mock;
        QVERIFY(mock.start());
        mock.handler = [](const QByteArray &, const QByteArray &, const QByteArray &,
                          const QByteArray &) {
            MockReply reply;
            reply.body = R"({"access_token":"rotated","refresh_token":"rotated-refresh","expires_in":3600})";
            return reply;
        };

        // The token is expired, so without validation the provider would POST the
        // refresh token to the insecure console URL.
        ProviderConfig badConsole;
        badConsole.id = "opencode-go";
        badConsole.type = "opencode-go";
        badConsole.name = "OpenCode Go";
        badConsole.secretKey = key;
        badConsole.options.insert("baseUrl", mock.baseUrl() + "/zen/go/v1");
        badConsole.options.insert("consoleUrl", QStringLiteral("http://example.com/console"));
        badConsole.options.insert("dbPath", files.filePath("missing-stats.db"));
        OpenCodeGoProvider p1(badConsole, &secrets);
        const ProviderSnapshot out1 = runFetch(p1);
        QCOMPARE(mock.methods.size(), 0);
        QCOMPARE(out1.connection, QStringLiteral("error"));
        QCOMPARE(out1.confidence, QStringLiteral("unavailable"));
        QVERIFY(!out1.error.isEmpty());
        QVERIFY(!out1.error.contains("secret-access-token"));
        QVERIFY(!out1.error.contains("secret-refresh-token"));
        QVERIFY(!out1.details.join(" ").contains("secret-access-token"));
        QVERIFY(!out1.details.join(" ").contains("secret-refresh-token"));

        // An insecure API base URL must not receive the Bearer token either, and the
        // console refresh must not run before validation.
        ProviderConfig badBase = badConsole;
        badBase.options.insert("baseUrl", QStringLiteral("http://example.com/zen/go/v1"));
        badBase.options.insert("consoleUrl", mock.baseUrl() + "/console");
        OpenCodeGoProvider p2(badBase, &secrets);
        const ProviderSnapshot out2 = runFetch(p2);
        QCOMPARE(mock.methods.size(), 0);
        QCOMPARE(out2.connection, QStringLiteral("error"));
        QVERIFY(!out2.error.isEmpty());
        QVERIFY(!out2.error.contains("secret-access-token"));
        QVERIFY(!out2.error.contains("secret-refresh-token"));
        QVERIFY(secrets.remove(key));
    }

    void openCodeGoUsage()
    {
        const QJsonDocument doc = jd(R"({"usage":{
            "rolling":{"status":"ok","percent":17,"resetsAt":"2026-12-22T08:06:42.000Z"},
            "weekly":{"status":"rate-limited","percent":100,"resetsAt":"2026-12-28T00:00:00.000Z"},
            "monthly":{"status":"ok","percent":30,"resetsAt":"2027-01-17T14:50:44.000Z"}}})");
        QVector<LimitInfo> limits;
        QString err;
        QVERIFY(OpenCodeGoProvider::parseUsage(doc, limits, err));
        QCOMPARE(limits.size(), 3);
        QCOMPARE(limits[0].id, QString("opencode-rolling"));
        QCOMPARE(limits[0].percent, 17.0);
        QCOMPARE(limits[0].remaining, 83.0);
        QCOMPARE(limits[0].resetsAt.toSecsSinceEpoch(), QDateTime::fromString("2026-12-22T08:06:42Z", Qt::ISODate).toSecsSinceEpoch());
        QCOMPARE(limits[1].note, QString("rate-limited"));
        QCOMPARE(limits[2].percent, 30.0);
        // Invalid payload
        QVector<LimitInfo> bad;
        QString err2;
        QVERIFY(!OpenCodeGoProvider::parseUsage(jd(R"({"usage":{}})"), bad, err2));
        QVERIFY(!err2.isEmpty());
    }

    void openRouterCreditsAndKey()
    {
        ProviderSnapshot s;
        QString err;
        OpenRouterProvider::parseCredits(jd(R"({"data":{"total_credits":50.0,"total_usage":12.5}})"), s, err);
        QVERIFY(err.isEmpty());
        QVERIFY(s.hasBalance);
        QCOMPARE(s.balanceAmount, 37.5);

        OpenRouterProvider::parseKey(jd(R"({"data":{
            "label":"sk-or-v1-abc","limit":20.0,"limit_remaining":5.5,"limit_reset":"2027-01-01T00:00:00Z",
            "usage":14.5,"usage_daily":0.5,"usage_weekly":4.25,"usage_monthly":14.5,
            "budgets":[{"id":"b1","name":"Monthly cap","interval":"monthly","limit":30,"remaining":15.5}]}})"), s, err);
        QVERIFY(err.isEmpty());
        QCOMPARE(s.limits.size(), 2);
        QCOMPARE(s.limits[0].id, QString("openrouter-key"));
        QCOMPARE(s.limits[0].unit, QString("usd"));
        QCOMPARE(s.limits[0].used, 14.5);
        QCOMPARE(s.limits[0].max, 20.0);
        QCOMPARE(s.limits[0].percent, 72.5);
        QCOMPARE(s.limits[1].scope, QString("budget"));
        QCOMPARE(s.limits[1].percent, 48.333333333333336);
        QVERIFY(s.hasCosts);
        QCOMPARE(s.costToday, 0.5);
        QCOMPARE(s.costWeek, 4.25);
        QCOMPARE(s.costMonth, 14.5);
        QCOMPARE(s.account, QString("sk-or-v1-abc"));
    }

    void openRouterReportsKeyParseErrorAfterCreditsForbidden()
    {
        MockHttpServer mock;
        mock.handler = [](const QByteArray &, const QByteArray &target,
                          const QByteArray &, const QByteArray &) {
            MockReply reply;
            if (target == "/credits") {
                reply.status = 403;
                reply.body = R"({"error":{"message":"forbidden"}})";
                return reply;
            }
            if (target == "/key") {
                reply.body = "not-json{{{";
                return reply;
            }
            reply.status = 404;
            return reply;
        };
        QVERIFY(mock.start());
        EnvVar keyEnv("AIUM_TEST_OPENROUTER_KEY");
        qputenv("AIUM_TEST_OPENROUTER_KEY", "***");
        ProviderConfig cfg;
        cfg.id = "openrouter";
        cfg.type = "openrouter";
        cfg.name = "OpenRouter";
        cfg.useEnvironment = true;
        cfg.envVar = "AIUM_TEST_OPENROUTER_KEY";
        cfg.options = QJsonObject{{"baseUrl", mock.baseUrl()}};
        OpenRouterProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        const QString unavail = out.unavailable.join("\n");
        QVERIFY2(unavail.contains("account balance"), qPrintable(unavail));
        QVERIFY2(unavail.contains("HTTP 403"), qPrintable(unavail));
        QVERIFY2(unavail.contains("key: invalid JSON response"), qPrintable(unavail));
        QVERIFY(out.unavailable.size() >= 2);
        QCOMPARE(out.authStatus, QString("authorized"));
        QCOMPARE(out.connection, QString("degraded"));
    }

    void antigravityGroups()
    {
        ProviderSnapshot s;
        QString err;
        const QByteArray out = R"({"status":"SUCCESS","command":{"name":"usage","data":{"groups":[
            {"name":"Gemini Models","description":"Models within this group: Gemini Neon","buckets":[
                {"id":"gemini-weekly","name":"Weekly Limit Remaining","window":"weekly","remaining_fraction":0.9874,"reset_time":"2026-12-29T03:57:45Z"},
                {"id":"gemini-5h","name":"Five Hour Limit Remaining","window":"5h","remaining_fraction":0.9797,"reset_time":"2026-12-22T08:57:45Z"}]},
            {"name":"Claude and GPT models","buckets":[
                {"id":"3p-weekly","name":"Weekly Limit Remaining","window":"weekly","remaining_fraction":0.9411,"reset_time":"2026-12-29T04:04:04Z"}]}]}}})";
        QVERIFY(AntigravityProvider::parseUsage(out, s, err));
        QCOMPARE(s.limits.size(), 3);
        QCOMPARE(s.limits[0].id, QString("antigravity-gemini-models-gemini-weekly"));
        QVERIFY(qAbs(s.limits[0].percent - 1.26) < 0.01);
        QVERIFY(qAbs(s.limits[0].remaining - 98.74) < 0.01);
        QCOMPARE(s.limits[1].window, QString("rolling"));
        QCOMPARE(s.limits[1].resetsAt.toSecsSinceEpoch(), QDateTime::fromString("2026-12-22T08:57:45Z", Qt::ISODate).toSecsSinceEpoch());
        QCOMPARE(s.subscription.source, QString("auto"));
        QVERIFY(!s.subscription.hasPrice);
        QVERIFY(!s.details.isEmpty());
    }

    void antigravityTextFallback()
    {
        ProviderSnapshot s;
        QString err;
        const QByteArray out = R"({"status":"SUCCESS","response":"Gemini Models\tWeekly Limit Remaining\t99%\t2026-12-29T03:57:45Z\nClaude and GPT models\tFive Hour Limit Remaining\t88%\t2026-12-22T09:04:04Z\n"})";
        QVERIFY(AntigravityProvider::parseUsage(out, s, err));
        QCOMPARE(s.limits.size(), 2);
        QCOMPARE(s.limits[0].percent, 1.0);
        QCOMPARE(s.limits[1].percent, 12.0);
        QCOMPARE(s.limits[1].window, QString("rolling"));
    }

    void copilotAiCredits()
    {
        ProviderSnapshot s;
        const QJsonDocument doc = jd(R"({"timePeriod":{"year":2026,"month":12},"usageItems":[
            {"product":"Copilot","sku":"Copilot AI Credits","model":"Fusion (Standard): Claude Sonnet 5.5",
             "unitType":"ai-credits","pricePerUnit":0.01,"grossQuantity":2.5,"grossAmount":0.025,
             "netQuantity":0.0,"netAmount":0.0,"tokenInput":100,"tokenOutput":400,"tokenCacheRead":50},
            {"product":"Copilot","sku":"Copilot AI Credits","model":"GPT-5",
             "unitType":"ai-credits","grossQuantity":1.5,"grossAmount":0.015,
             "netAmount":0.015,"tokenInput":10,"tokenOutput":20}]})");
        CopilotProvider::parseAiCreditUsage(doc, s);
        QVERIFY(s.hasTokens);
        QCOMPARE(s.inputTokens, qint64(110));
        QCOMPARE(s.outputTokens, qint64(420));
        QCOMPARE(s.cacheReadTokens, qint64(50));
        QCOMPARE(s.models.size(), 2);
        QVERIFY(s.hasCosts);
        // Monthly-only provider: today/week must be flagged unavailable, not $0.00.
        QVERIFY(!s.hasCostToday);
        QVERIFY(!s.hasCostWeek);
        QCOMPARE(s.costMonth, 0.015);
        const QJsonObject j = s.toJson();
        QVERIFY(j.value("costToday").isNull());
        QVERIFY(j.value("costWeek").isNull());
        QVERIFY(j.value("hasCostToday").isBool());
        QCOMPARE(j.value("hasCostToday").toBool(), false);
        QCOMPARE(j.value("hasCostWeek").toBool(), false);
        QCOMPARE(j.value("costMonth").toDouble(), 0.015);
        const ProviderSnapshot rt = ProviderSnapshot::fromJson(j);
        QVERIFY(rt.hasCosts);
        QVERIFY(!rt.hasCostToday);
        QVERIFY(!rt.hasCostWeek);
        QCOMPARE(rt.costMonth, 0.015);
        QCOMPARE(s.limits.size(), 1);
        QCOMPARE(s.limits[0].unit, QString("ai-credits"));
        QCOMPARE(s.limits[0].used, 4.0);
        QVERIFY(!s.limits[0].hasPercent);
        QVERIFY(!s.limits[0].hasMax);
    }

    void codexPayload()
    {
        ProviderSnapshot s;
        const QJsonDocument doc = jd(R"({"plan_type":"plus","email":"user@example.com",
            "rate_limit":{"primary_window":{"used_percent":12,"limit_window_seconds":18000,"reset_at":1797930000},
                          "secondary_window":{"used_percent":45,"limit_window_seconds":604800,"reset_at":1798500000}},
            "credits":{"has_credits":true,"balance":3.5},"rate_limit_reset_credits":{"available_count":2}})");
        CodexProvider::parseUsagePayload(doc, s);
        QCOMPARE(s.limits.size(), 2);
        QCOMPARE(s.limits[0].name, QString("5-hour limit"));
        QCOMPARE(s.limits[1].name, QString("Weekly limit"));
        QCOMPARE(s.limits[0].percent, 12.0);
        QCOMPARE(s.plan, QString("Plus"));
        QVERIFY(s.hasBalance);
        QCOMPARE(s.balanceAmount, 3.5);
        QVERIFY(s.details.join(" ").contains("Banked rate-limit resets: 2"));
    }

    void claudePayload()
    {
        ProviderSnapshot s;
        s.plan = "Pro";
        const QJsonDocument doc = jd(R"({"five_hour":{"utilization":0.25,"resets_at":"2026-12-22T10:00:00Z"},
            "seven_day":{"utilization":42.0,"resets_at":"2026-12-29T10:00:00Z"},
            "seven_day_sonnet":{"utilization":15,"resets_at":"2026-12-29T10:00:00Z"},
            "extra_usage":{"is_enabled":true,"used_credits":5.0,"monthly_limit":20.0,"currency":"USD"}})");
        ClaudeCodeProvider::parseUsagePayload(doc, s);
        QCOMPARE(s.limits.size(), 4);
        QCOMPARE(s.limits[0].percent, 25.0);
        QCOMPARE(s.limits[1].percent, 42.0);
        QCOMPARE(s.limits[2].percent, 15.0);
        QCOMPARE(s.limits[3].id, QString("claude-extra-usage"));
        QCOMPARE(s.limits[3].percent, 25.0);
        QCOMPARE(s.subscription.source, QString("auto"));
        QCOMPARE(s.subscription.name, QString("Pro"));
    }

    void deepSeekBalance()
    {
        ProviderSnapshot s;
        QString err;
        QVERIFY(DeepSeekProvider::parseBalance(jd(R"({"is_available":true,"balance_infos":[
            {"currency":"CNY","total_balance":"10.00","granted_balance":"1.00","topped_up_balance":"9.00"},
            {"currency":"USD","total_balance":"2.50","granted_balance":"0.50","topped_up_balance":"2.00"}]})"), s, err));
        QVERIFY(s.hasBalance);
        QCOMPARE(s.balanceCurrency, QString("USD"));
        QCOMPARE(s.balanceAmount, 2.5);
    }

    static qint64 costBucketStart(const QDate &day)
    {
        // Noon UTC keeps the local calendar date stable in every test timezone.
        return QDateTime(day, QTime(12, 0), QTimeZone::utc()).toSecsSinceEpoch();
    }

    static QJsonDocument openAiCostsDoc(const QList<QPair<QDate, double>> &buckets)
    {
        QJsonArray data;
        for (const auto &bucket : buckets) {
            data.append(QJsonObject{
                {"start_time", double(costBucketStart(bucket.first))},
                {"results", QJsonArray{QJsonObject{
                    {"amount", QJsonObject{{"value", bucket.second}, {"currency", "usd"}}}}}}});
        }
        return QJsonDocument(QJsonObject{{"object", "page"}, {"data", data}});
    }

    void openAiCosts()
    {
        const QDate today(2027, 1, 12);
        ProviderSnapshot s;
        QString err;
        const QJsonDocument doc = openAiCostsDoc({
            {today, 0.12},
            {today.addDays(-10), 1.50},
        });
        QVERIFY(OpenAIProvider::parseCosts(doc, s, err, today));
        QVERIFY(s.hasCosts);
        QCOMPARE(s.costToday, 0.12);
        QCOMPARE(s.costWeek, 0.12);
        QCOMPARE(s.costMonth, 1.62);
        QCOMPARE(s.daily.size(), 2);
    }

    void openAiCostsMonthBoundaries()
    {
        // 2027-01-05: week starts 2026-12-30, month starts 2027-01-01.
        const QDate today(2027, 1, 5);
        ProviderSnapshot s;
        QString err;
        const QJsonDocument doc = openAiCostsDoc({
            {today, 0.12},
            {QDate(2026, 12, 31), 0.30},
            {QDate(2026, 12, 26), 1.50},
        });
        QVERIFY(OpenAIProvider::parseCosts(doc, s, err, today));
        QVERIFY(s.hasCosts);
        QCOMPARE(s.costToday, 0.12);
        QCOMPARE(s.costWeek, 0.42);
        QCOMPARE(s.costMonth, 0.12);
        QCOMPARE(s.daily.size(), 3);
    }

    void openAiCostsEarlyMonthRegression()
    {
        // Regression: on days 1-10, "10 days ago" falls in the previous month and
        // must not be added to costMonth.
        const QDate today(2027, 1, 5);
        const QDate tenDaysAgo = today.addDays(-10);
        QVERIFY(tenDaysAgo.month() != today.month());
        ProviderSnapshot s;
        QString err;
        const QJsonDocument doc = openAiCostsDoc({
            {today, 0.12},
            {tenDaysAgo, 1.50},
        });
        QVERIFY(OpenAIProvider::parseCosts(doc, s, err, today));
        QVERIFY(s.hasCosts);
        QCOMPARE(s.costToday, 0.12);
        QCOMPARE(s.costWeek, 0.12);
        QCOMPARE(s.costMonth, 0.12);
        QCOMPARE(s.daily.size(), 2);
    }

    void openAiCostsWeekBoundary()
    {
        // 2027-01-12: week starts 2027-01-06; 2027-01-05 is outside the week but in month.
        const QDate today(2027, 1, 12);
        ProviderSnapshot s;
        QString err;
        const QJsonDocument doc = openAiCostsDoc({
            {today, 0.12},
            {QDate(2027, 1, 6), 0.30},
            {QDate(2027, 1, 5), 0.40},
        });
        QVERIFY(OpenAIProvider::parseCosts(doc, s, err, today));
        QVERIFY(s.hasCosts);
        QCOMPARE(s.costToday, 0.12);
        QCOMPARE(s.costWeek, 0.42);
        QCOMPARE(s.costMonth, 0.82);
        QCOMPARE(s.daily.size(), 3);
    }

    void openAiCostsMixedCurrenciesAreNotSummed()
    {
        const QDate today(2027, 1, 12);
        ProviderSnapshot s;
        QString err;
        QJsonArray data;
        data.append(QJsonObject{
            {"start_time", double(costBucketStart(today))},
            {"results", QJsonArray{
                QJsonObject{{"amount", QJsonObject{{"value", 0.12}, {"currency", "usd"}}}},
                QJsonObject{{"amount", QJsonObject{{"value", 5.00}, {"currency", "eur"}}}},
            }}});
        data.append(QJsonObject{
            {"start_time", double(costBucketStart(today.addDays(-1)))},
            {"results", QJsonArray{
                QJsonObject{{"amount", QJsonObject{{"value", 1.00}, {"currency", "usd"}}}},
            }}});
        const QJsonDocument doc(QJsonObject{{"data", data}});
        QVERIFY(OpenAIProvider::parseCosts(doc, s, err, today));
        QVERIFY(s.hasCosts);
        // EUR total 5.00 dominates USD total 1.12: the scalar totals never become 6.12.
        QCOMPARE(s.costCurrency, QString("EUR"));
        QCOMPARE(s.costToday, 5.0);
        QCOMPARE(s.costWeek, 5.0);
        QCOMPARE(s.costMonth, 5.0);
        QCOMPARE(s.daily.size(), 3);
        QVERIFY2(s.unavailable.join(" ").contains("mixed currencies"),
                 qPrintable(s.unavailable.join(" | ")));
        QMap<QString, double> perCurrencyToday;
        for (const DailyPoint &dp : s.daily)
            if (dp.date == today)
                perCurrencyToday[dp.currency] += dp.cost;
        QCOMPARE(perCurrencyToday.value("USD"), 0.12);
        QCOMPARE(perCurrencyToday.value("EUR"), 5.00);
    }

    void openAiAndAnthropicBucketDatesStayUtc()
    {
        const QDate today(2027, 1, 5);
        const QDateTime midnight(today, QTime(0, 0), QTimeZone::utc());
        ProviderSnapshot o;
        QString err;
        const QJsonDocument odoc(QJsonObject{
            {"data", QJsonArray{QJsonObject{
                 {"start_time", double(midnight.toSecsSinceEpoch())},
                 {"results", QJsonArray{QJsonObject{
                     {"amount", QJsonObject{{"value", 0.12}, {"currency", "usd"}}}}}}}}}});
        QVERIFY(OpenAIProvider::parseCosts(odoc, o, err, today));
        QCOMPARE(o.costToday, 0.12);
        QCOMPARE(o.daily.size(), 1);
        QCOMPARE(o.daily[0].date, today);

        const QString start = midnight.date().toString(Qt::ISODate) + QStringLiteral("T00:00:00Z");
        ProviderSnapshot a;
        const QJsonDocument adoc = jd(QString(R"({"data":[{"starting_at":"%1","results":[{"amount":"0.40","currency":"USD"}]}]})")
                                          .arg(start).toUtf8().constData());
        QVERIFY(AnthropicProvider::parseCosts(adoc, a, err, today));
        QCOMPARE(a.costToday, 0.4);
        QCOMPARE(a.daily.size(), 1);
        QCOMPARE(a.daily[0].date, today);
    }

    void anthropicCostsMixedCurrenciesAreNotSummed()
    {
        const QDate today(2027, 1, 5);
        ProviderSnapshot s;
        QString err;
        const QString start = today.toString(Qt::ISODate) + QStringLiteral("T12:00:00Z");
        const QJsonDocument doc = jd(QString(R"({"data":[
            {"starting_at":"%1","results":[
                {"amount":"3.00","currency":"USD"},
                {"amount":"5.00","currency":"EUR"}]}]})").arg(start).toUtf8().constData());
        QVERIFY(AnthropicProvider::parseCosts(doc, s, err, today));
        QVERIFY(s.hasCosts);
        QCOMPARE(s.costCurrency, QString("EUR"));
        QCOMPARE(s.costToday, 5.0);
        QCOMPARE(s.costMonth, 5.0);
        QCOMPARE(s.daily.size(), 2);
        QVERIFY2(s.unavailable.join(" ").contains("mixed currencies"),
                 qPrintable(s.unavailable.join(" | ")));
        QMap<QString, double> perCurrency;
        for (const DailyPoint &dp : s.daily)
            perCurrency[dp.currency] += dp.cost;
        QCOMPARE(perCurrency.value("USD"), 3.0);
        QCOMPARE(perCurrency.value("EUR"), 5.0);
    }

    void parseIsoNaiveTimestampUsesLocalZone()
    {
        if (qEnvironmentVariableIsSet("AIUM_TZ_PROBE")) {
            const QString tz = qEnvironmentVariable("AIUM_TZ_PROBE");
            const QTimeZone zone(tz.toUtf8());
            QVERIFY2(zone.isValid(), qPrintable(tz));
            const QDateTime expectedLocal(QDate(2027, 1, 15), QTime(12, 0), zone);
            // Prove the child process really runs in the requested time zone.
            QCOMPARE(QDateTime(QDate(2027, 1, 15), QTime(12, 0), QTimeZone::systemTimeZone()).toSecsSinceEpoch(),
                     expectedLocal.toSecsSinceEpoch());
            const QDateTime parsed = parseIso("2027-01-15T12:00:00");
            QVERIFY(parsed.isValid());
            QCOMPARE(parsed.timeSpec(), Qt::UTC);
            QCOMPARE(parsed.toSecsSinceEpoch(), expectedLocal.toSecsSinceEpoch());
            const int offsetHours = expectedLocal.offsetFromUtc() / 3600;
            QVERIFY(offsetHours == 1 || offsetHours == -5);
            QCOMPARE(parsed.time().hour(), 12 - offsetHours);
            const QDateTime withMs = parseIso("2027-07-15T12:00:00.500");
            QCOMPARE(withMs.timeSpec(), Qt::UTC);
            const QDateTime expectedMs(QDate(2027, 7, 15), QTime(12, 0, 0, 500), zone);
            QCOMPARE(withMs.toMSecsSinceEpoch(), expectedMs.toMSecsSinceEpoch());
            return;
        }
        for (const char *tz : {"Europe/Warsaw", "America/New_York"}) {
            QProcess proc;
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            env.insert("TZ", QString::fromLatin1(tz));
            env.insert("AIUM_TZ_PROBE", QString::fromLatin1(tz));
            proc.setProcessEnvironment(env);
            proc.start(QCoreApplication::applicationFilePath(),
                       {QStringLiteral("parseIsoNaiveTimestampUsesLocalZone")});
            QVERIFY2(proc.waitForStarted(5000), tz);
            QVERIFY2(proc.waitForFinished(15000), tz);
            const QByteArray output = proc.readAllStandardOutput() + proc.readAllStandardError();
            QVERIFY2(proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0,
                     qPrintable(QStringLiteral("%1 failed (exit %2): %3")
                                    .arg(QString::fromLatin1(tz))
                                    .arg(proc.exitCode())
                                    .arg(QString::fromUtf8(output))));
        }
    }

    void anthropicCosts()
    {
        const QDate today(2027, 1, 5);
        ProviderSnapshot s;
        QString err;
        const QString start = today.toString(Qt::ISODate) + QStringLiteral("T12:00:00Z");
        const QJsonDocument doc = jd(QString(R"({"data":[
            {"starting_at":"%1","results":[{"amount":"0.40","currency":"USD"},{"amount":0.10,"currency":"USD"}]}]})")
                                        .arg(start).toUtf8().constData());
        QVERIFY(AnthropicProvider::parseCosts(doc, s, err, today));
        QVERIFY(s.hasCosts);
        QCOMPARE(s.costToday, 0.5);
        QCOMPARE(s.costMonth, 0.5);
    }


    void hermesRemoteAnalyticsParsing()
    {
        ProviderSnapshot s;
        QJsonObject root;
        QJsonObject totals;
        totals.insert("total_input", 1500.0);
        totals.insert("total_output", 250.0);
        totals.insert("total_cache_read", 100.0);
        totals.insert("total_reasoning", 20.0);
        totals.insert("total_api_calls", 12.0);
        totals.insert("total_sessions", 4.0);
        root.insert("totals", totals);
        QJsonObject day;
        day.insert("day", "2026-12-22");
        day.insert("input_tokens", 1500);
        day.insert("output_tokens", 250);
        day.insert("estimated_cost", 0.0);
        day.insert("actual_cost", 0.0);
        day.insert("api_calls", 12);
        root.insert("daily", QJsonArray{day});
        QJsonObject model;
        model.insert("model", "deepseek-v4.1-flash");
        model.insert("billing_provider", "opencode-go");
        model.insert("input_tokens", 1500);
        model.insert("output_tokens", 250);
        model.insert("api_calls", 12);
        model.insert("estimated_cost", 0.0);
        root.insert("by_model", QJsonArray{model});
        HermesProvider::parseRemoteAnalytics(root, s);
        QVERIFY(s.hasTokens);
        QCOMPARE(s.inputTokens, 1500);
        QCOMPARE(s.outputTokens, 250);
        QCOMPARE(s.requests, 12);
        QCOMPARE(s.models.size(), 1);
        QCOMPARE(s.models[0].model, QString("deepseek-v4.1-flash · opencode-go"));
        QCOMPARE(s.daily.size(), 1);
    }

    void hermesRemoteFetchAndBearerAuth()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        QString seenAuth;
        connect(&server, &QTcpServer::newConnection, this, [&]() {
            while (QTcpSocket *sock = server.nextPendingConnection()) {
                connect(sock, &QTcpSocket::readyRead, this, [&, sock]() {
                    const QByteArray req = sock->readAll();
                    const int lineEnd = req.indexOf("\r\n");
                    const QString line = QString::fromUtf8(req.left(lineEnd));
                    const QString path = line.split(' ').value(1);
                    for (const QByteArray &h : req.split('\n')) {
                        const int colon = h.indexOf(':');
                        if (colon > 0 && h.left(colon).trimmed().toLower() == "authorization")
                            seenAuth = QString::fromUtf8(h.mid(colon + 1)).trimmed();
                    }
                    QByteArray body;
                    if (path.startsWith("/api/analytics/usage"))
                        body = R"({"totals":{"total_input":420,"total_output":80,"total_cache_read":0,"total_reasoning":0,"total_api_calls":3,"total_sessions":1},"daily":[],"by_model":[]})";
                    else if (path.startsWith("/api/status"))
                        body = R"({"version":"1.0","gateway_running":true,"active_agents":2,"active_sessions":1})";
                    else
                        body = "{}";
                    sock->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                                + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    sock->disconnectFromHost();
                });
                connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            }
        });
        const QString tokenJson = QString::fromUtf8(QJsonDocument(QJsonObject{
            {"access_token", "test-access"}, {"refresh_token", "test-refresh"},
            {"expires_at", double(QDateTime::currentSecsSinceEpoch() + 3600)}
        }).toJson(QJsonDocument::Compact));
        qputenv("AIUM_TEST_HERMES_TOKEN", tokenJson.toUtf8());
        ProviderConfig cfg;
        cfg.id = "hermes"; cfg.type = "hermes"; cfg.name = "Hermes Agent";
        cfg.useEnvironment = true; cfg.envVar = "AIUM_TEST_HERMES_TOKEN";
        cfg.options.insert("baseUrl", QString("http://127.0.0.1:%1").arg(server.serverPort()));
        HermesProvider p(cfg, nullptr);
        ProviderSnapshot out;
        QEventLoop loop;
        QTimer timeout;
        timeout.setSingleShot(true);
        connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
        p.fetch([&](const ProviderSnapshot &s) { out = s; loop.quit(); });
        timeout.start(5000);
        loop.exec();
        qunsetenv("AIUM_TEST_HERMES_TOKEN");
        QCOMPARE(out.authStatus, QString("authorized"));
        QCOMPARE(out.connection, QString("online"));
        QCOMPARE(out.inputTokens, 420);
        QCOMPARE(out.outputTokens, 80);
        QCOMPARE(out.extras.value("activeAgents").toInt(), 2);
        QCOMPARE(seenAuth, QString("Bearer test-access"));
        QVERIFY(out.details.join(" ").contains("Hermes version"));
    }

    void codexRefreshesExpiredCliSession()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString authFile = dir.path() + "/auth.json";
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const QString oldAccess = testJwt(QJsonObject{{"exp", now - 60}, {"sub", "old-access"}});
        const QString newAccess = testJwt(QJsonObject{{"exp", now + 864000}, {"sub", "new-access"}});
        const QString newId = testIdToken(now + 864000, "new@example.com", "plus", "acct-new");
        QVERIFY(!writeCliAuth(authFile, oldAccess, "old-refresh",
                              testIdToken(now - 60, "old@example.com", "plus", "acct-cli")).isEmpty());

        MockHttpServer mock;
        int tokenCalls = 0, usageCalls = 0;
        QByteArray tokenBody, seenAuth, seenAccount;
        mock.handler = [&](const QByteArray &method, const QByteArray &target,
                           const QByteArray &headers, const QByteArray &body) {
            MockReply reply;
            if (method == "POST" && target == "/oauth/token") {
                ++tokenCalls;
                tokenBody = body;
                reply.body = QJsonDocument(QJsonObject{
                    {"access_token", newAccess}, {"refresh_token", "new-refresh"},
                    {"id_token", newId}, {"expires_in", 864000}}).toJson(QJsonDocument::Compact);
                return reply;
            }
            if (method == "GET" && target == "/wham/usage") {
                ++usageCalls;
                for (const QByteArray &line : headers.split('\n')) {
                    const int colon = line.indexOf(':');
                    if (colon <= 0)
                        continue;
                    const QByteArray name = line.left(colon).trimmed().toLower();
                    const QString value = QString::fromUtf8(line.mid(colon + 1).trimmed());
                    if (name == "authorization") seenAuth = value.toUtf8();
                    if (name == "chatgpt-account-id") seenAccount = value.toUtf8();
                }
                reply.body = QJsonDocument(codexUsageJson()).toJson(QJsonDocument::Compact);
                return reply;
            }
            reply.status = 404;
            reply.body = "{}";
            return reply;
        };
        QVERIFY(mock.start());

        ProviderConfig cfg;
        cfg.id = "codex"; cfg.type = "codex"; cfg.name = "ChatGPT / Codex";
        cfg.secretKey = "codex-token";
        cfg.options = QJsonObject{
            {"authFile", authFile},
            {"codexAuthSource", "cli"},
            {"usageUrl", mock.baseUrl() + "/wham/usage"},
            {"tokenUrl", mock.baseUrl() + "/oauth/token"},
            {"sessionsDir", dir.path() + "/sessions"},
        };
        CodexProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(out.authStatus, QString("authorized"));
        QCOMPARE(out.connection, QString("online"));
        QCOMPARE(out.plan, QString("Plus"));
        QCOMPARE(out.account, QString("user@example.com"));
        QCOMPARE(out.subscription.name, QString("ChatGPT Plus"));
        QCOMPARE(out.subscription.source, QString("auto"));
        QCOMPARE(out.limits.size(), 2);
        QCOMPARE(out.limits[0].percent, 23.0);
        QCOMPARE(out.limits[1].percent, 51.0);
        QVERIFY(out.limits[0].resetsAt.isValid());
        QVERIFY(out.lastSuccessAt.isValid());
        QVERIFY(out.hasBalance);
        QCOMPARE(out.balanceAmount, 3.5);
        QVERIFY(out.details.join(" ").contains("Banked rate-limit resets: 2"));
        QCOMPARE(tokenCalls, 1);
        QCOMPARE(usageCalls, 1);

        const QJsonObject tokenReq = QJsonDocument::fromJson(tokenBody).object();
        QCOMPARE(tokenReq.value("grant_type").toString(), QString("refresh_token"));
        QCOMPARE(tokenReq.value("refresh_token").toString(), QString("old-refresh"));
        QCOMPARE(tokenReq.value("client_id").toString(), QString::fromLatin1(CodexAuth::kClientId));
        QVERIFY(seenAuth == "Bearer " + newAccess.toUtf8());
        QVERIFY(seenAccount == "acct-new");

        QJsonObject updated;
        QVERIFY(CodexAuth::loadAuthFile(authFile, &updated));
        const QJsonObject tokens = updated.value("tokens").toObject();
        QCOMPARE(tokens.value("access_token").toString(), newAccess);
        QCOMPARE(tokens.value("refresh_token").toString(), QString("new-refresh"));
        QCOMPARE(tokens.value("account_id").toString(), QString("acct-new"));
        QCOMPARE(updated.value("agent_identity").toObject().value("opaque").toString(), QString("preserve-me"));
        QVERIFY(!QJsonDocument(out.toJson()).toJson().contains(newAccess.toUtf8()));
        QVERIFY(!QJsonDocument(out.toJson()).toJson().contains("new-refresh"));
    }

    void codexRefreshesAfter401AndRetries()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString authFile = dir.path() + "/auth.json";
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const QString oldAccess = testJwt(QJsonObject{{"exp", now + 3600}, {"sub", "still-valid-locally"}});
        const QString newAccess = testJwt(QJsonObject{{"exp", now + 7200}, {"sub", "refreshed"}});
        const QString newId = testIdToken(now + 7200, "user@example.com", "plus", "acct-cli");
        QVERIFY(!writeCliAuth(authFile, oldAccess, "refresh-2", newId).isEmpty());

        MockHttpServer mock;
        int usageCalls = 0, tokenCalls = 0;
        bool sawRefreshedBearer = false;
        mock.handler = [&](const QByteArray &, const QByteArray &target,
                           const QByteArray &headers, const QByteArray &) {
            MockReply reply;
            if (target == "/oauth/token") {
                ++tokenCalls;
                reply.body = QJsonDocument(QJsonObject{
                    {"access_token", newAccess}, {"refresh_token", "refresh-2b"},
                    {"id_token", newId}}).toJson(QJsonDocument::Compact);
                return reply;
            }
            if (target == "/wham/usage") {
                ++usageCalls;
                if (usageCalls == 1) {
                    reply.status = 401;
                    reply.body = R"({"error":"token_expired"})";
                    return reply;
                }
                for (const QByteArray &line : headers.split('\n'))
                    if (line.toLower().startsWith("authorization:")
                        && line.contains(newAccess.toUtf8()))
                        sawRefreshedBearer = true;
                reply.body = QJsonDocument(codexUsageJson()).toJson(QJsonDocument::Compact);
                return reply;
            }
            reply.status = 404;
            return reply;
        };
        QVERIFY(mock.start());

        ProviderConfig cfg;
        cfg.id = "codex"; cfg.type = "codex"; cfg.name = "ChatGPT / Codex";
        cfg.options = QJsonObject{
            {"authFile", authFile}, {"codexAuthSource", "cli"},
            {"usageUrl", mock.baseUrl() + "/wham/usage"},
            {"tokenUrl", mock.baseUrl() + "/oauth/token"},
            {"sessionsDir", dir.path() + "/sessions"},
        };
        CodexProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(out.authStatus, QString("authorized"));
        QCOMPARE(out.connection, QString("online"));
        QCOMPARE(out.limits.size(), 2);
        QCOMPARE(usageCalls, 2);
        QCOMPARE(tokenCalls, 1);
        QVERIFY(sawRefreshedBearer);
        QJsonObject updated;
        QVERIFY(CodexAuth::loadAuthFile(authFile, &updated));
        QCOMPARE(updated.value("tokens").toObject().value("refresh_token").toString(), QString("refresh-2b"));
    }

    void codexPermanentFailureExpiredAndLocalTokensAreNotQuota()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString authFile = dir.path() + "/auth.json";
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const QString oldAccess = testJwt(QJsonObject{{"exp", now - 120}});
        const QString idToken = testIdToken(now - 120, "user@example.com", "plus", "acct-cli");
        QVERIFY(!writeCliAuth(authFile, oldAccess, "dead-refresh", idToken).isEmpty());

        const QString sessionsDir = dir.path() + "/sessions/2026/12/22";
        QVERIFY(QDir().mkpath(sessionsDir));
        QFile log(sessionsDir + "/rollout.jsonl");
        QVERIFY(log.open(QIODevice::WriteOnly | QIODevice::Text));
        log.write(R"({"type":"session_meta","payload":{"model":"gpt-5-codex"}})" "\n");
        log.write(R"({"type":"event_msg","payload":{"type":"token_count","info":{"total_token_usage":{"input_tokens":1234,"output_tokens":456,"cached_input_tokens":100,"reasoning_output_tokens":20}}}})" "\n");
        log.close();

        MockHttpServer mock;
        mock.handler = [&](const QByteArray &, const QByteArray &target,
                           const QByteArray &, const QByteArray &) {
            MockReply reply;
            if (target == "/oauth/token") {
                reply.status = 400;
                reply.body = R"({"error":"invalid_grant","error_description":"Refresh token expired"})";
                return reply;
            }
            reply.status = 500;
            return reply;
        };
        QVERIFY(mock.start());

        ProviderConfig cfg;
        cfg.id = "codex"; cfg.type = "codex"; cfg.name = "ChatGPT / Codex";
        cfg.options = QJsonObject{
            {"authFile", authFile}, {"codexAuthSource", "cli"},
            {"usageUrl", mock.baseUrl() + "/wham/usage"},
            {"tokenUrl", mock.baseUrl() + "/oauth/token"},
            {"sessionsDir", dir.path() + "/sessions"},
        };
        CodexProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(out.authStatus, QString("expired"));
        QCOMPARE(out.connection, QString("error"));
        QVERIFY(out.error.contains("sign in again", Qt::CaseInsensitive));
        QVERIFY(out.extras.value("needsLogin").toBool());
        QVERIFY(out.limits.isEmpty());
        // Local history remains visible but is explicitly not quota usage.
        QVERIFY(out.hasTokens);
        QCOMPARE(out.inputTokens, qint64(1234));
        QCOMPARE(out.outputTokens, qint64(456));
        QCOMPARE(out.extras.value("tokensScope").toString(), QString("local-logs"));
        QVERIFY(out.details.join(" ").contains("not quota usage"));
        QVERIFY(!out.error.contains("dead-refresh"));
        // The original CLI auth file is untouched after a permanent refresh failure.
        QJsonObject after;
        QVERIFY(CodexAuth::loadAuthFile(authFile, &after));
        QCOMPARE(after.value("tokens").toObject().value("refresh_token").toString(), QString("dead-refresh"));
    }

    void codexTransientRefreshFailureNotExpired()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString authFile = dir.path() + "/auth.json";
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const QString oldAccess = testJwt(QJsonObject{{"exp", now - 120}});
        QVERIFY(!writeCliAuth(authFile, oldAccess, "refresh-3",
                              testIdToken(now - 120, "user@example.com", "plus", "acct-cli")).isEmpty());
        MockHttpServer mock;
        mock.handler = [&](const QByteArray &, const QByteArray &target,
                           const QByteArray &, const QByteArray &) {
            MockReply reply;
            if (target == "/oauth/token") {
                reply.status = 503;
                reply.body = R"({"error":"temporarily_unavailable"})";
                return reply;
            }
            reply.status = 500;
            return reply;
        };
        QVERIFY(mock.start());
        ProviderConfig cfg;
        cfg.id = "codex"; cfg.type = "codex"; cfg.name = "ChatGPT / Codex";
        cfg.options = QJsonObject{
            {"authFile", authFile}, {"codexAuthSource", "cli"},
            {"usageUrl", mock.baseUrl() + "/wham/usage"},
            {"tokenUrl", mock.baseUrl() + "/oauth/token"},
            {"sessionsDir", dir.path() + "/sessions"},
        };
        CodexProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        QVERIFY(out.authStatus != "expired");
        QCOMPARE(out.authStatus, QString("unknown"));
        QCOMPARE(out.connection, QString("error"));
        QVERIFY(out.error.contains("temporarily unavailable"));
        QVERIFY(!out.error.contains("expired", Qt::CaseInsensitive));
        QVERIFY(!out.extras.value("needsLogin").toBool());
        QJsonObject after;
        QVERIFY(CodexAuth::loadAuthFile(authFile, &after));
        QCOMPARE(after.value("tokens").toObject().value("refresh_token").toString(), QString("refresh-3"));
    }

    void codexForbiddenAndRateLimitedNotExpired()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString authFile = dir.path() + "/auth.json";
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const QString access = testJwt(QJsonObject{{"exp", now + 3600}});
        QVERIFY(!writeCliAuth(authFile, access, "refresh-4",
                              testIdToken(now + 3600, "user@example.com", "plus", "acct-cli")).isEmpty());
        MockHttpServer mock;
        int calls = 0;
        mock.handler = [&](const QByteArray &, const QByteArray &target,
                           const QByteArray &, const QByteArray &) {
            MockReply reply;
            if (target == "/wham/usage") {
                ++calls;
                reply.status = calls == 1 ? 403 : 429;
                reply.body = "{}";
                return reply;
            }
            reply.status = 500;
            return reply;
        };
        QVERIFY(mock.start());
        ProviderConfig cfg;
        cfg.id = "codex"; cfg.type = "codex"; cfg.name = "ChatGPT / Codex";
        cfg.options = QJsonObject{
            {"authFile", authFile}, {"codexAuthSource", "cli"},
            {"usageUrl", mock.baseUrl() + "/wham/usage"},
            {"tokenUrl", mock.baseUrl() + "/oauth/token"},
            {"sessionsDir", dir.path() + "/sessions"},
        };
        CodexProvider p(cfg, nullptr);
        const ProviderSnapshot forbidden = runFetch(p);
        QCOMPARE(forbidden.authStatus, QString("authorized"));
        QCOMPARE(forbidden.connection, QString("degraded"));
        QVERIFY(forbidden.error.contains("403"));
        QVERIFY(!forbidden.error.contains("expired", Qt::CaseInsensitive));
        const ProviderSnapshot limited = runFetch(p);
        QCOMPARE(limited.authStatus, QString("authorized"));
        QCOMPARE(limited.connection, QString("degraded"));
        QVERIFY(limited.error.contains("429"));
        QVERIFY(!limited.extras.value("needsLogin").toBool());
    }

    void codexAppSessionRefreshPersistsInSecretStore()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray oldDataDir = qgetenv("AIUM_DATA_DIR");
        qputenv("AIUM_DATA_DIR", (dir.path() + "/data").toUtf8());
        qputenv("AIUM_ALLOW_MEMORY_SECRETS", "1");
        SecretStore store;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const QString oldAccess = testJwt(QJsonObject{{"exp", now - 60}});
        const QString newAccess = testJwt(QJsonObject{{"exp", now + 3600}});
        const QString newId = testIdToken(now + 3600, "app@example.com", "plus", "acct-app");
        QJsonObject appDoc{
            {"auth_mode", "chatgpt"},
            {"tokens", QJsonObject{{"access_token", oldAccess},
                                    {"refresh_token", "app-refresh"},
                                    {"id_token", testIdToken(now - 60, "app@example.com", "plus", "acct-app")},
                                    {"account_id", "acct-app"}}},
        };
        QVERIFY(store.set("codex-token", QString::fromUtf8(QJsonDocument(appDoc).toJson(QJsonDocument::Compact))));

        MockHttpServer mock;
        mock.handler = [&](const QByteArray &, const QByteArray &target,
                           const QByteArray &, const QByteArray &body) {
            MockReply reply;
            if (target == "/oauth/token") {
                const QJsonObject req = QJsonDocument::fromJson(body).object();
                if (req.value("refresh_token").toString() != "app-refresh") {
                    reply.status = 400;
                    reply.body = R"({"error":"invalid_grant"})";
                    return reply;
                }
                reply.body = QJsonDocument(QJsonObject{
                    {"access_token", newAccess}, {"refresh_token", "app-refresh-2"},
                    {"id_token", newId}}).toJson(QJsonDocument::Compact);
                return reply;
            }
            reply.body = QJsonDocument(codexUsageJson()).toJson(QJsonDocument::Compact);
            return reply;
        };
        QVERIFY(mock.start());
        ProviderConfig cfg;
        cfg.id = "codex"; cfg.type = "codex"; cfg.name = "ChatGPT / Codex";
        cfg.secretKey = "codex-token";
        cfg.options = QJsonObject{
            {"codexAuthSource", "app"},
            {"authFile", dir.path() + "/missing-auth.json"},
            {"usageUrl", mock.baseUrl() + "/wham/usage"},
            {"tokenUrl", mock.baseUrl() + "/oauth/token"},
            {"sessionsDir", dir.path() + "/sessions"},
        };
        CodexProvider p(cfg, &store);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(out.authStatus, QString("authorized"));
        QCOMPARE(out.connection, QString("online"));
        QCOMPARE(out.extras.value("authSource").toString(), QString("app"));
        QCOMPARE(out.limits.size(), 2);
        CodexAuth::TokenInfo stored;
        QVERIFY(CodexAuth::parseAuthJson(store.get("codex-token").toUtf8(), &stored));
        QCOMPARE(stored.accessToken, newAccess);
        QCOMPARE(stored.refreshToken, QString("app-refresh-2"));
        QVERIFY(!QFileInfo::exists(dir.path() + "/missing-auth.json"));
        if (oldDataDir.isEmpty())
            qunsetenv("AIUM_DATA_DIR");
        else
            qputenv("AIUM_DATA_DIR", oldDataDir);
    }

    void claudeRefreshesExpiredCredentials()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString credFile = dir.path() + "/.credentials.json";
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        const QJsonObject doc{
            {"claudeAiOauth", QJsonObject{
                {"accessToken", "claude-old"},
                {"refreshToken", "claude-refresh"},
                {"expiresAt", double(nowMs - 60000)},
                {"subscriptionType", "max"},
                {"scopes", QJsonArray{"user:inference", "user:profile"}},
                {"extraField", "keep-me"},
            }},
            {"topLevelKeep", true},
        };
        QString err;
        QVERIFY(CodexAuth::writeJsonFileAtomic(credFile, doc, &err));

        MockHttpServer mock;
        int tokenCalls = 0, usageCalls = 0;
        QByteArray seenAuth;
        mock.handler = [&](const QByteArray &, const QByteArray &target,
                           const QByteArray &headers, const QByteArray &body) {
            MockReply reply;
            if (target == "/v1/oauth/token") {
                ++tokenCalls;
                const QJsonObject req = QJsonDocument::fromJson(body).object();
                if (req.value("refresh_token").toString() != "claude-refresh"
                    || req.value("client_id").toString() != QString("9d1c250a-e61b-44d9-88ed-5944d1962f5e")) {
                    reply.status = 400;
                    reply.body = R"({"error":"invalid_grant"})";
                    return reply;
                }
                reply.body = QJsonDocument(QJsonObject{
                    {"access_token", "claude-new"}, {"refresh_token", "claude-refresh-2"},
                    {"expires_in", 3600}}).toJson(QJsonDocument::Compact);
                return reply;
            }
            if (target == "/api/oauth/usage") {
                ++usageCalls;
                for (const QByteArray &line : headers.split('\n'))
                    if (line.toLower().startsWith("authorization:"))
                        seenAuth = line.mid(line.indexOf(':') + 1).trimmed();
                reply.body = R"({"five_hour":{"utilization":0.25,"resets_at":"2026-12-22T10:00:00Z"},
                                 "seven_day":{"utilization":42.0,"resets_at":"2026-12-29T10:00:00Z"}})";
                return reply;
            }
            reply.status = 404;
            return reply;
        };
        QVERIFY(mock.start());
        ProviderConfig cfg;
        cfg.id = "claude-code"; cfg.type = "claude-code"; cfg.name = "Claude / Claude Code";
        cfg.options = QJsonObject{
            {"credentialsFile", credFile},
            {"projectsDir", dir.path() + "/projects"},
            {"tokenUrl", mock.baseUrl() + "/v1/oauth/token"},
            {"usageUrl", mock.baseUrl() + "/api/oauth/usage"},
        };
        ClaudeCodeProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(out.authStatus, QString("authorized"));
        QCOMPARE(out.connection, QString("online"));
        QCOMPARE(out.plan, QString("Claude Max"));
        QCOMPARE(out.limits.size(), 2);
        QCOMPARE(out.limits[0].percent, 25.0);
        QVERIFY(out.lastSuccessAt.isValid());
        QCOMPARE(tokenCalls, 1);
        QCOMPARE(usageCalls, 1);
        QVERIFY(seenAuth.contains("Bearer claude-new"));
        QJsonObject after;
        QVERIFY(CodexAuth::loadAuthFile(credFile, &after));
        const QJsonObject oauth = after.value("claudeAiOauth").toObject();
        QCOMPARE(oauth.value("accessToken").toString(), QString("claude-new"));
        QCOMPARE(oauth.value("refreshToken").toString(), QString("claude-refresh-2"));
        QVERIFY(oauth.value("expiresAt").toDouble() > double(nowMs));
        QCOMPARE(oauth.value("extraField").toString(), QString("keep-me"));
        QVERIFY(after.value("topLevelKeep").toBool());
        QVERIFY(!QJsonDocument(out.toJson()).toJson().contains("claude-new"));
    }

    void hermesTransientRefreshNotExpired()
    {
        MockHttpServer mock;
        mock.handler = [&](const QByteArray &, const QByteArray &target,
                           const QByteArray &, const QByteArray &) {
            MockReply reply;
            if (target == "/auth/native/refresh") {
                reply.status = 503;
                reply.body = R"({"error":"unavailable"})";
                return reply;
            }
            reply.status = 401;
            reply.body = "{}";
            return reply;
        };
        QVERIFY(mock.start());
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const QString tokenJson = QString::fromUtf8(QJsonDocument(QJsonObject{
            {"access_token", "hermes-access"}, {"refresh_token", "hermes-refresh"},
            {"expires_at", double(now - 60)}}).toJson(QJsonDocument::Compact));
        qputenv("AIUM_TEST_HERMES_TOKEN2", tokenJson.toUtf8());
        ProviderConfig cfg;
        cfg.id = "hermes"; cfg.type = "hermes"; cfg.name = "Hermes Agent";
        cfg.useEnvironment = true; cfg.envVar = "AIUM_TEST_HERMES_TOKEN2";
        cfg.options.insert("baseUrl", mock.baseUrl());
        HermesProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        qunsetenv("AIUM_TEST_HERMES_TOKEN2");
        QCOMPARE(out.authStatus, QString("unknown"));
        QVERIFY(out.connection == "error" || out.connection == "offline");
        QVERIFY(out.error.contains("503"));
        QVERIFY(!out.error.contains("expired", Qt::CaseInsensitive));
    }

    void opencodeDetectionPrefersV2Db()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        EnvVar xdg("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", tmp.path().toUtf8());

        QVERIFY(writeFile(tmp.path() + "/opencode/auth.json",
                          R"({"opencode-go":{"type":"key","key":"stale-auth-key"}})"));
        QVERIFY(makeOpenCodeDb(tmp.path(),
                               {{"opencode", R"({"type":"key","key":"fresh-db-key"})"}}));
        QString src;
        QCOMPARE(Detection::existingOpenCodeKey(&src), QString("fresh-db-key"));
        QCOMPARE(src, QString("opencode.db"));
        QVector<Detection::OpenCodeCredential> cands = Detection::existingOpenCodeCandidates();
        QCOMPARE(cands.size(), 2);
        QCOMPARE(cands[0].value, QString("fresh-db-key"));
        QCOMPARE(cands[0].source, QString("opencode.db"));
        QCOMPARE(cands[1].value, QString("stale-auth-key"));
        QCOMPARE(cands[1].source, QString("opencode-auth.json"));

        const QJsonObject info = Detection::detectAll();
        const QJsonObject ocInfo = info.value("opencode-go").toObject();
        QCOMPARE(ocInfo.value("existingAuth").toBool(), true);
        QCOMPARE(ocInfo.value("existingSource").toString(), QString("opencode.db"));
        QVERIFY(!ocInfo.contains("key"));
        const QByteArray infoJson = QJsonDocument(info).toJson(QJsonDocument::Compact);
        QVERIFY(!infoJson.contains("fresh-db-key"));
        QVERIFY(!infoJson.contains("stale-auth-key"));

        // OAuth credential shape in the v2 store: only the access token is exposed.
        QVERIFY(makeOpenCodeDb(
            tmp.path(),
            {{"opencode", R"({"type":"oauth","access":"fresh-access","refresh":"fresh-refresh","expires":1799999999000})"}}));
        src.clear();
        QCOMPARE(Detection::existingOpenCodeKey(&src), QString("fresh-access"));
        QCOMPARE(src, QString("opencode.db"));
        cands = Detection::existingOpenCodeCandidates();
        QVERIFY(!cands.isEmpty());
        for (const auto &c : cands)
            QVERIFY(c.value != QString("fresh-refresh"));

        // Without the v2 store the legacy auth.json OAuth shape is used.
        QVERIFY(QFile::remove(tmp.path() + "/opencode/opencode.db"));
        QVERIFY(writeFile(tmp.path() + "/opencode/auth.json",
                          R"({"opencode-go":{"type":"oauth","access":"legacy-access","refresh":"legacy-refresh","expires":1799999999000}})"));
        src.clear();
        QCOMPARE(Detection::existingOpenCodeKey(&src), QString("legacy-access"));
        QCOMPARE(src, QString("opencode-auth.json"));
        cands = Detection::existingOpenCodeCandidates();
        for (const auto &c : cands)
            QVERIFY(c.value != QString("legacy-refresh"));
    }

    void openCodeFallbackAfter401()
    {
        QTemporaryDir dataHome;
        QTemporaryDir files;
        QVERIFY(dataHome.isValid() && files.isValid());
        EnvVar xdg("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", dataHome.path().toUtf8());
        EnvVar e1("OPENCODE_GO_API_KEY");
        EnvVar e2("OPENCODE_API_KEY");
        qputenv("OPENCODE_GO_API_KEY", "");
        qputenv("OPENCODE_API_KEY", "");

        const QString staleKeyFile = files.filePath("key.txt");
        QVERIFY(writeFile(staleKeyFile, "stale-key"));
        QVERIFY(makeOpenCodeDb(dataHome.path(),
                               {{"opencode", R"({"type":"key","key":"fresh-db-key"})"}}));

        MockHttp mock;
        QVERIFY(mock.start());
        QStringList seenAuth;
        mock.handler = [&](const MockHttp::Request &r) {
            if (r.method == "GET" && r.path == "/zen/go/v1/usage") {
                const QByteArray auth = bearerOf(r);
                seenAuth.append(QString::fromUtf8(auth));
                if (auth == "Bearer stale-key")
                    return mockJson(401, R"({"error":"unauthorized"})");
                if (auth == "Bearer fresh-db-key")
                    return mockJson(200, kOpenCodeUsage);
            }
            if (r.method == "GET" && r.path == "/zen/go/v1/models")
                return mockJson(200, R"({"data":[{"id":"model-a"}]})");
            return mockJson(404, "{}");
        };

        ProviderConfig cfg;
        cfg.id = "opencode-go";
        cfg.type = "opencode-go";
        cfg.name = "OpenCode Go";
        cfg.secretKey = "aium-test-oc-api-key";
        cfg.options.insert("baseUrl", mock.url("/zen/go/v1"));
        cfg.options.insert("keyFile", staleKeyFile);
        cfg.options.insert("dbPath", files.filePath("missing-stats.db"));
        OpenCodeGoProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(out.authStatus, QString("authorized"));
        QCOMPARE(out.connection, QString("online"));
        QCOMPARE(out.limits.size(), 3);
        QCOMPARE(seenAuth.size(), 2);
        QCOMPARE(seenAuth[0], QString("Bearer stale-key"));
        QCOMPARE(seenAuth[1], QString("Bearer fresh-db-key"));
        QVERIFY(out.details.join(" ").contains("Trying existing OpenCode CLI authorization (opencode.db)"));
    }

    void opencodeOAuthRefreshOn401AndSave()
    {
        EnvVar e1("OPENCODE_GO_API_KEY");
        EnvVar e2("OPENCODE_API_KEY");
        qputenv("OPENCODE_GO_API_KEY", "");
        qputenv("OPENCODE_API_KEY", "");
        QTemporaryDir files;
        QVERIFY(files.isValid());
        EnvVar dataDirEnv("AIUM_DATA_DIR");
        qputenv("AIUM_DATA_DIR", files.filePath("data").toUtf8());
        IsolatedSecrets isolated;

        SecretStore secrets;
        const QString key = QStringLiteral("aium-test-oc-oauth-refresh");
        const QJsonObject tokenSet{
            {"type", "oauth"},
            {"access_token", "old-access"},
            {"refresh_token", "old-refresh"},
            {"expires_at", double(QDateTime::currentMSecsSinceEpoch() + 3600000)},
            {"org_id", "org-1"},
        };
        QString err;
        QVERIFY2(secrets.set(key, QString::fromUtf8(QJsonDocument(tokenSet).toJson(QJsonDocument::Compact)), &err),
                 qPrintable(err));

        MockHttp mock;
        QVERIFY(mock.start());
        QList<QMap<QString, QString>> refreshForms;
        QStringList usageAuth;
        mock.handler = [&](const MockHttp::Request &r) {
            if (r.method == "POST" && r.path == "/console/auth/device/token") {
                refreshForms.append(r.form);
                return mockJson(200, R"({"access_token":"new-access","refresh_token":"new-refresh","expires_in":3600,"org_id":"org-1"})");
            }
            if (r.method == "GET" && r.path == "/zen/go/v1/usage") {
                const QByteArray auth = bearerOf(r);
                usageAuth.append(QString::fromUtf8(auth));
                if (auth == "Bearer old-access")
                    return mockJson(401, R"({"error":"unauthorized"})");
                if (auth == "Bearer new-access")
                    return mockJson(200, kOpenCodeUsage);
            }
            if (r.method == "GET" && r.path == "/zen/go/v1/models")
                return mockJson(200, R"({"data":[]})");
            return mockJson(404, "{}");
        };

        ProviderConfig cfg;
        cfg.id = "opencode-go";
        cfg.type = "opencode-go";
        cfg.name = "OpenCode Go";
        cfg.secretKey = key;
        cfg.options.insert("baseUrl", mock.url("/zen/go/v1"));
        cfg.options.insert("consoleUrl", mock.url("/console"));
        cfg.options.insert("dbPath", files.filePath("missing-stats.db"));
        OpenCodeGoProvider p(cfg, &secrets);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(out.authStatus, QString("authorized"));
        QCOMPARE(out.limits.size(), 3);
        QCOMPARE(refreshForms.size(), 1);
        QCOMPARE(refreshForms[0].value("grant_type"), QString("refresh_token"));
        QCOMPARE(refreshForms[0].value("refresh_token"), QString("old-refresh"));
        QCOMPARE(refreshForms[0].value("client_id"), QString("opencode-cli"));
        QCOMPARE(usageAuth.size(), 2);
        QCOMPARE(usageAuth[0], QString("Bearer old-access"));
        QCOMPARE(usageAuth[1], QString("Bearer new-access"));

        const QJsonObject saved = QJsonDocument::fromJson(secrets.get(key).toUtf8()).object();
        QCOMPARE(saved.value("type").toString(), QString("oauth"));
        QCOMPARE(saved.value("access_token").toString(), QString("new-access"));
        QCOMPARE(saved.value("refresh_token").toString(), QString("new-refresh"));
        QCOMPARE(saved.value("org_id").toString(), QString("org-1"));
        QVERIFY(saved.value("expires_at").toDouble() > double(QDateTime::currentMSecsSinceEpoch()));
        QVERIFY(secrets.remove(key));
    }

    void opencodeOAuthProactiveRefresh()
    {
        EnvVar e1("OPENCODE_GO_API_KEY");
        EnvVar e2("OPENCODE_API_KEY");
        qputenv("OPENCODE_GO_API_KEY", "");
        qputenv("OPENCODE_API_KEY", "");
        QTemporaryDir files;
        QVERIFY(files.isValid());
        EnvVar dataDirEnv("AIUM_DATA_DIR");
        qputenv("AIUM_DATA_DIR", files.filePath("data").toUtf8());
        IsolatedSecrets isolated;

        SecretStore secrets;
        const QString key = QStringLiteral("aium-test-oc-oauth-proactive");
        const QJsonObject tokenSet{
            {"type", "oauth"},
            {"access_token", "old-access"},
            {"refresh_token", "old-refresh"},
            {"expires_at", double(QDateTime::currentMSecsSinceEpoch() - 1000)},
        };
        QString err;
        QVERIFY2(secrets.set(key, QString::fromUtf8(QJsonDocument(tokenSet).toJson(QJsonDocument::Compact)), &err),
                 qPrintable(err));

        MockHttp mock;
        QVERIFY(mock.start());
        QStringList usageAuth;
        int refreshCalls = 0;
        mock.handler = [&](const MockHttp::Request &r) {
            if (r.method == "POST" && r.path == "/console/auth/device/token") {
                ++refreshCalls;
                return mockJson(200, R"({"access_token":"fresh-access","refresh_token":"fresh-refresh","expires_in":3600})");
            }
            if (r.method == "GET" && r.path == "/zen/go/v1/usage") {
                const QByteArray auth = bearerOf(r);
                usageAuth.append(QString::fromUtf8(auth));
                if (auth == "Bearer fresh-access")
                    return mockJson(200, kOpenCodeUsage);
                return mockJson(401, R"({"error":"unauthorized"})");
            }
            if (r.method == "GET" && r.path == "/zen/go/v1/models")
                return mockJson(200, R"({"data":[]})");
            return mockJson(404, "{}");
        };

        ProviderConfig cfg;
        cfg.id = "opencode-go";
        cfg.type = "opencode-go";
        cfg.name = "OpenCode Go";
        cfg.secretKey = key;
        cfg.options.insert("baseUrl", mock.url("/zen/go/v1"));
        cfg.options.insert("consoleUrl", mock.url("/console"));
        cfg.options.insert("dbPath", files.filePath("missing-stats.db"));
        OpenCodeGoProvider p(cfg, &secrets);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(out.authStatus, QString("authorized"));
        QCOMPARE(refreshCalls, 1);
        QCOMPARE(usageAuth.size(), 1);
        QCOMPARE(usageAuth[0], QString("Bearer fresh-access"));
        const QJsonObject saved = QJsonDocument::fromJson(secrets.get(key).toUtf8()).object();
        QCOMPARE(saved.value("access_token").toString(), QString("fresh-access"));
        QCOMPARE(saved.value("refresh_token").toString(), QString("fresh-refresh"));
        QVERIFY(secrets.remove(key));
    }

    void opencodeConcurrentRefreshRotatesTokenOnce()
    {
        EnvVar e1("OPENCODE_GO_API_KEY");
        EnvVar e2("OPENCODE_API_KEY");
        qputenv("OPENCODE_GO_API_KEY", "");
        qputenv("OPENCODE_API_KEY", "");
        QTemporaryDir files;
        QVERIFY(files.isValid());
        EnvVar dataDir("AIUM_DATA_DIR");
        qputenv("AIUM_DATA_DIR", files.filePath("data").toUtf8());
        IsolatedSecrets isolated;

        SecretStore secrets;
        const QString key = QStringLiteral("aium-test-oc-oauth-concurrent");
        const QJsonObject tokenSet{
            {"type", "oauth"},
            {"access_token", "old-access"},
            {"refresh_token", "old-refresh"},
            {"expires_at", double(QDateTime::currentMSecsSinceEpoch() + 3600000)},
            {"org_id", "org-1"},
        };
        QString err;
        QVERIFY2(secrets.set(key, QString::fromUtf8(QJsonDocument(tokenSet).toJson(QJsonDocument::Compact)), &err),
                 qPrintable(err));

        MockHttp mock;
        QVERIFY(mock.start());
        int refreshCalls = 0;
        int usageOk = 0;
        int usageRejected = 0;
        bool lockHeldDuringRefresh = false;
        mock.handler = [&](const MockHttp::Request &r) {
            if (r.method == "POST" && r.path == "/console/auth/device/token") {
                ++refreshCalls;
                lockHeldDuringRefresh = QFile::exists(files.filePath("data/opencode-auth.lock"));
                return mockJson(200, R"({"access_token":"new-access","refresh_token":"new-refresh","expires_in":3600,"org_id":"org-1"})");
            }
            if (r.method == "GET" && r.path == "/zen/go/v1/usage") {
                const QByteArray auth = bearerOf(r);
                if (auth == "Bearer new-access") {
                    ++usageOk;
                    return mockJson(200, kOpenCodeUsage);
                }
                ++usageRejected;
                return mockJson(401, R"({"error":"unauthorized"})");
            }
            if (r.method == "GET" && r.path == "/zen/go/v1/models")
                return mockJson(200, R"({"data":[]})");
            return mockJson(404, "{}");
        };

        ProviderConfig cfg;
        cfg.id = "opencode-go";
        cfg.type = "opencode-go";
        cfg.name = "OpenCode Go";
        cfg.secretKey = key;
        cfg.options.insert("baseUrl", mock.url("/zen/go/v1"));
        cfg.options.insert("consoleUrl", mock.url("/console"));
        cfg.options.insert("dbPath", files.filePath("missing-stats.db"));
        OpenCodeGoProvider p1(cfg, &secrets);
        OpenCodeGoProvider p2(cfg, &secrets);

        ProviderSnapshot out1;
        ProviderSnapshot out2;
        int finished = 0;
        QEventLoop loop;
        QTimer timeout;
        timeout.setSingleShot(true);
        QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
        p1.fetch([&](const ProviderSnapshot &s) {
            out1 = s;
            if (++finished == 2)
                loop.quit();
        });
        p2.fetch([&](const ProviderSnapshot &s) {
            out2 = s;
            if (++finished == 2)
                loop.quit();
        });
        if (finished < 2) {
            timeout.start(8000);
            loop.exec();
        }
        QCOMPARE(finished, 2);
        QCOMPARE(out1.authStatus, QString("authorized"));
        QCOMPARE(out2.authStatus, QString("authorized"));
        QCOMPARE(out1.connection, QString("online"));
        QCOMPARE(out2.connection, QString("online"));
        // Both attempts shared one serialized rotation: the second process reused the
        // token persisted by the first instead of replaying the stale refresh token.
        QCOMPARE(refreshCalls, 1);
        QVERIFY(lockHeldDuringRefresh);
        QCOMPARE(usageOk, 2);
        QVERIFY(usageRejected >= 2);
        const QJsonObject saved = QJsonDocument::fromJson(secrets.get(key).toUtf8()).object();
        QCOMPARE(saved.value("access_token").toString(), QString("new-access"));
        QCOMPARE(saved.value("refresh_token").toString(), QString("new-refresh"));
        QVERIFY(out1.details.join(" ").contains("verified") == false);
        QVERIFY(out2.details.join(" ").contains("verified") == false);
        // The advisory lock file is removed once the refresh completes.
        QVERIFY(!QFile::exists(files.filePath("data/opencode-auth.lock")));
        QVERIFY(secrets.remove(key));
    }

    void secretStoreRemoveSecretToolReportsResult()
    {
        QTemporaryDir files;
        QVERIFY(files.isValid());
        const QString bin = files.filePath("bin");
        QVERIFY(QDir().mkpath(bin));
        const QString log = files.filePath("secret-tool.log");
        const QString failFlag = files.filePath("fail");
        const QString script = bin + "/secret-tool";
        QVERIFY(writeFile(script,
                          "#!/bin/sh\n"
                          "echo \"$@\" >> \"$FAKE_SECRET_TOOL_LOG\"\n"
                          "if [ -f \"$FAKE_SECRET_TOOL_FAIL\" ]; then echo 'secret service unavailable' >&2; exit 1; fi\n"
                          "exit 0\n",
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        EnvVar pathEnv("PATH");
        qputenv("PATH", bin.toUtf8());
        EnvVar logEnv("FAKE_SECRET_TOOL_LOG");
        qputenv("FAKE_SECRET_TOOL_LOG", log.toUtf8());
        EnvVar failEnv("FAKE_SECRET_TOOL_FAIL");
        qputenv("FAKE_SECRET_TOOL_FAIL", failFlag.toUtf8());

        // No KWallet service and no reachable session bus for this test.
        EnvVar busEnv("DBUS_SESSION_BUS_ADDRESS");
        qputenv("DBUS_SESSION_BUS_ADDRESS", ("unix:path=" + files.filePath("no-bus")).toUtf8());
        QDBusConnection::disconnectFromBus("session");

        SecretStore store;
        QString err;
        QVERIFY2(store.remove("st-key", &err), qPrintable(err));
        QFile lf(log);
        QVERIFY(lf.open(QIODevice::ReadOnly));
        const QString logged = QString::fromUtf8(lf.readAll());
        QVERIFY2(logged.contains("clear application ai-usage-monitor key aium:st-key"), qPrintable(logged));

        QVERIFY(writeFile(failFlag, "1"));
        err.clear();
        QVERIFY(!store.remove("st-key", &err));
        QVERIFY2(err.contains("secret service unavailable"), qPrintable(err));

        QDBusConnection::disconnectFromBus("session");
    }

    void hermesRefreshSaveFailureIsReported()
    {
        MockHttpServer mock;
        int refreshCalls = 0;
        int analyticsCalls = 0;
        mock.handler = [&](const QByteArray &, const QByteArray &target, const QByteArray &,
                           const QByteArray &) {
            MockReply reply;
            if (target == "/auth/native/refresh") {
                ++refreshCalls;
                reply.body = R"({"access_token":"retry-access","refresh_token":"new-refresh","expires_at":4102444800})";
                return reply;
            }
            if (target.startsWith("/api/")) {
                ++analyticsCalls;
                reply.body = R"({"totals":{"total_input":1,"total_output":1,"total_api_calls":1},"daily":[],"by_model":[]})";
                return reply;
            }
            reply.status = 404;
            reply.body = "{}";
            return reply;
        };
        QVERIFY(mock.start());
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const QString tokenJson = QString::fromUtf8(QJsonDocument(QJsonObject{
            {"access_token", "expired-access"}, {"refresh_token", "old-refresh"},
            {"expires_at", double(now - 600)}}).toJson(QJsonDocument::Compact));
        EnvVar tokenEnv("AIUM_TEST_HERMES_TOKEN_FAIL");
        qputenv("AIUM_TEST_HERMES_TOKEN_FAIL", tokenJson.toUtf8());
        EnvVar memEnv("AIUM_ALLOW_MEMORY_SECRETS");
        qunsetenv("AIUM_ALLOW_MEMORY_SECRETS");
        QTemporaryDir noTools;
        QVERIFY(noTools.isValid());
        EnvVar pathEnv("PATH");
        qputenv("PATH", noTools.path().toUtf8());
        EnvVar busEnv("DBUS_SESSION_BUS_ADDRESS");
        qputenv("DBUS_SESSION_BUS_ADDRESS", ("unix:path=" + noTools.filePath("no-bus")).toUtf8());
        QDBusConnection::disconnectFromBus("session");

        SecretStore secrets;
        ProviderConfig cfg;
        cfg.id = "hermes";
        cfg.type = "hermes";
        cfg.name = "Hermes Agent";
        cfg.useEnvironment = true;
        cfg.envVar = "AIUM_TEST_HERMES_TOKEN_FAIL";
        cfg.secretKey = QStringLiteral("hermes-session-test");
        cfg.options.insert("baseUrl", QString("http://127.0.0.1:%1").arg(mock.server.serverPort()));
        HermesProvider p(cfg, &secrets);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(refreshCalls, 1);
        QCOMPARE(analyticsCalls, 0);
        QCOMPARE(out.connection, QString("error"));
        QCOMPARE(out.authStatus, QString("unknown"));
        QVERIFY2(out.error.contains("could not be saved", Qt::CaseInsensitive), qPrintable(out.error));
        QVERIFY2(out.details.join(" ").contains("could not be saved"), qPrintable(out.details.join(" | ")));
        QDBusConnection::disconnectFromBus("session");
    }

    void opencodeAuthFailureSingleMessageKeepsLocalStats()
    {
        QTemporaryDir dataHome;
        QTemporaryDir files;
        QVERIFY(dataHome.isValid() && files.isValid());
        EnvVar xdg("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", dataHome.path().toUtf8());
        EnvVar e1("OPENCODE_GO_API_KEY");
        EnvVar e2("OPENCODE_API_KEY");
        qputenv("OPENCODE_GO_API_KEY", "");
        qputenv("OPENCODE_API_KEY", "");

        const QString keyFile = files.filePath("bad-key.txt");
        QVERIFY(writeFile(keyFile, "bad-key"));
        const QString statsDb = files.filePath("stats.db");
        QVERIFY(makeLocalStatsDb(statsDb));

        MockHttp mock;
        QVERIFY(mock.start());
        mock.handler = [&](const MockHttp::Request &r) {
            if (r.method == "GET" && r.path == "/zen/go/v1/usage")
                return mockJson(401, R"({"error":"unauthorized"})");
            return mockJson(404, "{}");
        };

        ProviderConfig cfg;
        cfg.id = "opencode-go";
        cfg.type = "opencode-go";
        cfg.name = "OpenCode Go";
        cfg.secretKey = "aium-test-unused-key";
        cfg.options.insert("baseUrl", mock.url("/zen/go/v1"));
        cfg.options.insert("keyFile", keyFile);
        cfg.options.insert("dbPath", statsDb);
        OpenCodeGoProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(out.authStatus, QString("unauthorized"));
        QCOMPARE(out.connection, QString("error"));
        QCOMPARE(out.error, QString("OpenCode Go authorization failed. Sign in again."));
        QVERIFY(!out.error.contains("401"));
        QVERIFY(out.unavailable.join(" ").contains("HTTP 401"));
        QVERIFY(out.limits.isEmpty());
        QVERIFY(out.hasTokens);
        QCOMPARE(out.inputTokens, qint64(1000));
        QCOMPARE(out.outputTokens, qint64(200));
        QCOMPARE(out.models.size(), 1);
        QCOMPARE(out.models[0].model, QString("gpt-test"));
    }

    void claudeLocalLogsDedupeCacheCreationAndIncrementalCache()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString projects = dir.filePath("projects");
        const QString cache = dir.filePath("cache");
        const QString projA = projects + "/proj-a";
        const QString projB = projects + "/proj-b";
        QVERIFY(QDir().mkpath(projA));
        QVERIFY(QDir().mkpath(projB));
        const QString fileA = projA + "/session.jsonl";
        const QString fileB = projB + "/session.jsonl";
        const QByteArray linesA =
            R"({"type":"assistant","timestamp":"2026-12-20T10:00:00Z","message":{"id":"msg_1","model":"claude-sonnet-4","usage":{"input_tokens":100,"output_tokens":20,"cache_read_input_tokens":30,"cache_creation_input_tokens":40}}})" "\n"
            // Duplicate streaming entry for the same message.id must not double tokens.
            R"({"type":"assistant","timestamp":"2026-12-20T10:00:01Z","message":{"id":"msg_1","model":"claude-sonnet-4","usage":{"input_tokens":100,"output_tokens":20,"cache_read_input_tokens":30,"cache_creation_input_tokens":40}}})" "\n"
            R"({"type":"assistant","timestamp":"2026-12-21T11:30:00Z","uuid":"u-2","message":{"model":"claude-sonnet-4","usage":{"input_tokens":10,"output_tokens":5,"cache_creation_input_tokens":7}}})" "\n";
        const QByteArray linesB =
            // Same message.id in another project log must be counted once globally.
            R"({"type":"assistant","timestamp":"2026-12-20T10:05:00Z","message":{"id":"msg_1","model":"claude-sonnet-4","usage":{"input_tokens":100,"output_tokens":20}}})" "\n"
            R"({"type":"assistant","timestamp":"2026-12-21T12:00:00Z","message":{"id":"msg_3","model":"claude-opus-4","usage":{"input_tokens":1000,"output_tokens":200,"cache_read_input_tokens":300,"cache_creation_input_tokens":50}}})" "\n";
        QVERIFY(writeFile(fileA, linesA));
        QVERIFY(writeFile(fileB, linesB));

        ProviderConfig cfg;
        cfg.id = "claude-code";
        cfg.type = "claude-code";
        cfg.name = "Claude / Claude Code";
        cfg.options = QJsonObject{
            {"credentialsFile", dir.filePath("missing-credentials.json")},
            {"projectsDir", projects},
            {"cacheDir", cache},
        };
        ClaudeCodeProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        QVERIFY(out.hasTokens);
        QCOMPARE(out.requests, qint64(3));
        QCOMPARE(out.inputTokens, qint64(100 + 10 + 1000));
        QCOMPARE(out.outputTokens, qint64(20 + 5 + 200));
        QCOMPARE(out.cacheReadTokens, qint64(30 + 300));
        QCOMPARE(out.cacheCreationTokens, qint64(40 + 7 + 50));
        QCOMPARE(out.models.size(), 2);
        QCOMPARE(out.daily.size(), 3); // 20th sonnet, 21st sonnet, 21st opus
        int reqSum = 0;
        QSet<QString> days;
        for (const auto &d : out.daily)
            days.insert(d.date.toString(Qt::ISODate));
        QVERIFY(days.contains("2026-12-20"));
        QVERIFY(days.contains("2026-12-21"));
        for (const auto &m : out.models)
            reqSum += int(m.requests);
        QCOMPARE(reqSum, 3);
        QVERIFY(QFileInfo::exists(cache + "/claude-local-cache.json"));

        // Second poll with unchanged files must reuse the cache: corrupt file A
        // in place (same size) and restore its mtime; correct stats prove the
        // file was not re-read.
        const QDateTime mtimeA = QFileInfo(fileA).lastModified();
        QByteArray garbage(linesA.size(), 'x');
        garbage.append('\n');
        garbage.chop(1);
        QVERIFY(writeFile(fileA, garbage));
        {
            QFile f(fileA);
            QVERIFY(f.open(QIODevice::ReadWrite));
            QVERIFY(f.setFileTime(mtimeA, QFileDevice::FileModificationTime));
        }
        QCOMPARE(QFileInfo(fileA).size(), qint64(linesA.size()));
        QCOMPARE(QFileInfo(fileA).lastModified().toMSecsSinceEpoch(), mtimeA.toMSecsSinceEpoch());
        const QDateTime cacheMtime = QFileInfo(cache + "/claude-local-cache.json").lastModified();
        const ProviderSnapshot cachedOut = runFetch(p);
        QCOMPARE(cachedOut.inputTokens, out.inputTokens);
        QCOMPARE(cachedOut.outputTokens, out.outputTokens);
        QCOMPARE(cachedOut.cacheCreationTokens, out.cacheCreationTokens);
        QCOMPARE(cachedOut.requests, out.requests);
        QCOMPARE(QFileInfo(cache + "/claude-local-cache.json").lastModified().toMSecsSinceEpoch(),
                 cacheMtime.toMSecsSinceEpoch());

        // Appending a new complete line only parses the new suffix.
        {
            QFile f(fileA);
            QVERIFY(f.open(QIODevice::Append));
            f.write(R"({"type":"assistant","timestamp":"2026-12-22T08:00:00Z","message":{"id":"msg_4","model":"claude-sonnet-4","usage":{"input_tokens":11,"output_tokens":3,"cache_creation_input_tokens":4}}})" "\n");
        }
        const ProviderSnapshot appended = runFetch(p);
        QCOMPARE(appended.inputTokens, out.inputTokens + 11);
        QCOMPARE(appended.outputTokens, out.outputTokens + 3);
        QCOMPARE(appended.cacheCreationTokens, out.cacheCreationTokens + 4);
        QCOMPARE(appended.requests, out.requests + 1);
    }

    void codexLocalLogsEventTimestampsRequestsAndIncrementalCache()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sessions = dir.filePath("sessions");
        const QString cache = dir.filePath("cache");
        const QString dayDir = sessions + "/2026/12/20";
        QVERIFY(QDir().mkpath(dayDir));
        const QString logPath = dayDir + "/rollout.jsonl";
        const QByteArray firstLines =
            R"({"type":"session_meta","payload":{"model":"gpt-5-codex"}})" "\n"
            R"({"timestamp":"2026-12-20T10:00:00Z","type":"event_msg","payload":{"type":"token_count","info":{"total_token_usage":{"input_tokens":100,"output_tokens":20,"cached_input_tokens":10,"reasoning_output_tokens":5}}}})" "\n"
            R"({"timestamp":"2026-12-20T11:00:00Z","type":"event_msg","payload":{"type":"token_count","info":{"total_token_usage":{"input_tokens":150,"output_tokens":30,"cached_input_tokens":15,"reasoning_output_tokens":8}}}})" "\n"
            R"({"timestamp":"2026-12-21T09:00:00Z","type":"event_msg","payload":{"type":"token_count","info":{"total_token_usage":{"input_tokens":250,"output_tokens":50,"cached_input_tokens":25,"reasoning_output_tokens":10}}}})" "\n";
        QVERIFY(writeFile(logPath, firstLines));
        // File mtime is deliberately a different day: event timestamps must win.
        {
            QFile f(logPath);
            QVERIFY(f.open(QIODevice::ReadWrite));
            QVERIFY(f.setFileTime(QDateTime(QDate(2027, 1, 1), QTime(12, 0)),
                                  QFileDevice::FileModificationTime));
        }

        ProviderConfig cfg;
        cfg.id = "codex";
        cfg.type = "codex";
        cfg.name = "ChatGPT / Codex";
        cfg.options = QJsonObject{
            {"codexAuthSource", "none"},
            {"sessionsDir", sessions},
            {"cacheDir", cache},
        };
        CodexProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        QVERIFY(out.hasTokens);
        QCOMPARE(out.inputTokens, qint64(250));
        QCOMPARE(out.outputTokens, qint64(50));
        QCOMPARE(out.cacheReadTokens, qint64(25));
        QCOMPARE(out.reasoningTokens, qint64(10));
        QCOMPARE(out.requests, qint64(3));
        QCOMPARE(out.models.size(), 1);
        QCOMPARE(out.models[0].requests, qint64(3));
        QCOMPARE(out.daily.size(), 2);
        QCOMPARE(out.daily[0].date, QDate(2026, 12, 20));
        QCOMPARE(out.daily[0].inputTokens, qint64(150));
        QCOMPARE(out.daily[0].outputTokens, qint64(30));
        QCOMPARE(out.daily[0].requests, qint64(2));
        QCOMPARE(out.daily[1].date, QDate(2026, 12, 21));
        QCOMPARE(out.daily[1].inputTokens, qint64(100));
        QCOMPARE(out.daily[1].outputTokens, qint64(20));
        QCOMPARE(out.daily[1].requests, qint64(1));

        // Unchanged file: second poll must not re-read it.
        const QDateTime mtime = QFileInfo(logPath).lastModified();
        QByteArray garbage(firstLines.size(), 'x');
        QVERIFY(writeFile(logPath, garbage));
        {
            QFile f(logPath);
            QVERIFY(f.open(QIODevice::ReadWrite));
            QVERIFY(f.setFileTime(mtime, QFileDevice::FileModificationTime));
        }
        QCOMPARE(QFileInfo(logPath).lastModified().toMSecsSinceEpoch(), mtime.toMSecsSinceEpoch());
        const ProviderSnapshot cachedOut = runFetch(p);
        QCOMPARE(cachedOut.inputTokens, out.inputTokens);
        QCOMPARE(cachedOut.requests, out.requests);
        QCOMPARE(cachedOut.daily.size(), 2);

        // Appended event extends cumulative totals by the delta on its own day.
        {
            QFile f(logPath);
            QVERIFY(f.open(QIODevice::Append));
            f.write(R"({"timestamp":"2026-12-22T08:00:00Z","type":"event_msg","payload":{"type":"token_count","info":{"total_token_usage":{"input_tokens":300,"output_tokens":70,"cached_input_tokens":30,"reasoning_output_tokens":12}}}})" "\n");
        }
        const ProviderSnapshot appended = runFetch(p);
        QCOMPARE(appended.inputTokens, qint64(300));
        QCOMPARE(appended.outputTokens, qint64(70));
        QCOMPARE(appended.requests, qint64(4));
        QCOMPARE(appended.daily.size(), 3);
        QCOMPARE(appended.daily[2].date, QDate(2026, 12, 22));
        QCOMPARE(appended.daily[2].inputTokens, qint64(50));
        QCOMPARE(appended.daily[2].requests, qint64(1));
    }

    void sqliteLocalStatsCacheReusesUnchangedAndRefreshesOnChange()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString dbPath = dir.filePath("hermes-state.db");
        const QString conn = QStringLiteral("aium_test_hermes_cache");
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", conn);
            db.setDatabaseName(dbPath);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec("CREATE TABLE session_model_usage (session_id text, model text, billing_provider text, "
                           "input_tokens integer, output_tokens integer, cache_read_tokens integer, "
                           "reasoning_tokens integer, estimated_cost_usd real, actual_cost_usd real, api_call_count integer)"));
            QVERIFY(q.exec("CREATE TABLE sessions (id text, project_id text, cwd text, git_repo_root text, "
                           "started_at integer, ended_at integer, last_activity_at integer, model text, "
                           "input_tokens integer, output_tokens integer, estimated_cost_usd real)"));
            const qint64 now = QDateTime::currentSecsSinceEpoch();
            QVERIFY(q.exec(QStringLiteral("INSERT INTO sessions VALUES ('s1','','/tmp/proj','',%1,NULL,%2,'gpt-4',100,20,0.25)").arg(now - 60).arg(now - 10)));
            QVERIFY(q.exec("INSERT INTO session_model_usage VALUES ('s1','gpt-4','openai',100,20,5,2,0.25,0,3)"));
            db.close();
        }
        QSqlDatabase::removeDatabase(conn);

        localstats::resetCounters();
        ProviderConfig cfg;
        cfg.id = "hermes";
        cfg.type = "hermes";
        cfg.name = "Hermes Agent";
        cfg.options = QJsonObject{
            {"projectsDb", dir.filePath("missing-projects.db")},
            {"kanbanDb", dir.filePath("missing-kanban.db")},
        };
        HermesProvider p(cfg, nullptr);
        ProviderSnapshot s1;
        QString err;
        QVERIFY2(p.readLocalStats(dbPath, s1, err), qPrintable(err));
        QCOMPARE(s1.inputTokens, qint64(100));
        QCOMPARE(s1.requests, qint64(3));
        QCOMPARE(localstats::misses(), quint64(1));
        QCOMPARE(localstats::hits(), quint64(0));

        ProviderSnapshot s2;
        QVERIFY(p.readLocalStats(dbPath, s2, err));
        QCOMPARE(s2.inputTokens, qint64(100));
        QCOMPARE(s2.models.size(), 1);
        QCOMPARE(localstats::misses(), quint64(1));
        QCOMPARE(localstats::hits(), quint64(1));

        // Changing the database invalidates the cached aggregation.
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", conn);
            db.setDatabaseName(dbPath);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec("UPDATE session_model_usage SET input_tokens=300, api_call_count=7"));
            QVERIFY(q.exec("UPDATE sessions SET input_tokens=300"));
        }
        QSqlDatabase::removeDatabase(conn);
        {
            QFile f(dbPath);
            QVERIFY(f.open(QIODevice::ReadWrite));
            QVERIFY(f.setFileTime(QDateTime::currentDateTime().addSecs(5),
                                  QFileDevice::FileModificationTime));
        }
        ProviderSnapshot s3;
        QVERIFY(p.readLocalStats(dbPath, s3, err));
        QCOMPARE(s3.inputTokens, qint64(300));
        QCOMPARE(s3.requests, qint64(7));
        QCOMPARE(localstats::misses(), quint64(2));
        QCOMPARE(localstats::hits(), quint64(1));
    }

    void opencodeLocalStatsCacheReusesUnchangedAndRefreshesOnChange()
    {
        QTemporaryDir dataHome;
        QTemporaryDir files;
        QVERIFY(dataHome.isValid() && files.isValid());
        EnvVar xdg("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", dataHome.path().toUtf8());
        EnvVar e1("OPENCODE_GO_API_KEY");
        EnvVar e2("OPENCODE_API_KEY");
        qputenv("OPENCODE_GO_API_KEY", "");
        qputenv("OPENCODE_API_KEY", "");
        IsolatedSecrets isolated;

        const QString keyFile = files.filePath("bad-key.txt");
        QVERIFY(writeFile(keyFile, "bad-key"));
        const QString statsDb = files.filePath("stats.db");
        QVERIFY(makeLocalStatsDb(statsDb));

        MockHttp mock;
        QVERIFY(mock.start());
        mock.handler = [&](const MockHttp::Request &r) {
            if (r.method == "GET" && r.path == "/zen/go/v1/usage")
                return mockJson(401, R"({"error":"unauthorized"})");
            return mockJson(404, "{}");
        };
        ProviderConfig cfg;
        cfg.id = "opencode-go";
        cfg.type = "opencode-go";
        cfg.name = "OpenCode Go";
        cfg.secretKey = "aium-test-unused-key";
        cfg.options.insert("baseUrl", mock.url("/zen/go/v1"));
        cfg.options.insert("keyFile", keyFile);
        cfg.options.insert("dbPath", statsDb);
        OpenCodeGoProvider p(cfg, nullptr);

        localstats::resetCounters();
        const ProviderSnapshot out1 = runFetch(p);
        QVERIFY(out1.hasTokens);
        QCOMPARE(out1.inputTokens, qint64(1000));
        QVERIFY(localstats::misses() >= 1);
        const quint64 missesAfterFirst = localstats::misses();

        const ProviderSnapshot out2 = runFetch(p);
        QCOMPARE(out2.inputTokens, qint64(1000));
        QCOMPARE(localstats::misses(), missesAfterFirst);
        QVERIFY(localstats::hits() >= 1);

        // Modify the database: the next poll must recompute.
        {
            const QString conn = QStringLiteral("aium_test_oc_cache_update");
            {
                QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", conn);
                db.setDatabaseName(statsDb);
                QVERIFY(db.open());
                QSqlQuery q(db);
                QVERIFY(q.exec("UPDATE session_v2 SET tokens_input=2000"));
                db.close();
            }
            QSqlDatabase::removeDatabase(conn);
            QFile f(statsDb);
            QVERIFY(f.open(QIODevice::ReadWrite));
            QVERIFY(f.setFileTime(QDateTime::currentDateTime().addSecs(5),
                                  QFileDevice::FileModificationTime));
        }
        const ProviderSnapshot out3 = runFetch(p);
        QCOMPARE(out3.inputTokens, qint64(2000));
        QVERIFY(localstats::misses() > missesAfterFirst);
    }

    void hermesLocalStatsKanbanBoardsAndActualDailyCost()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QString stateDb = dir.filePath("state.db");
        {
            const QString conn = QStringLiteral("aium_test_hermes_state");
            {
                QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", conn);
                db.setDatabaseName(stateDb);
                QVERIFY(db.open());
                QSqlQuery q(db);
                QVERIFY(q.exec("CREATE TABLE session_model_usage (session_id text, model text, billing_provider text, "
                               "input_tokens integer, output_tokens integer, cache_read_tokens integer, "
                               "reasoning_tokens integer, estimated_cost_usd real, actual_cost_usd real, api_call_count integer)"));
                QVERIFY(q.exec("CREATE TABLE sessions (id text, project_id text, cwd text, git_repo_root text, "
                               "started_at integer, ended_at integer, last_activity_at integer, model text, "
                               "input_tokens integer, output_tokens integer, estimated_cost_usd real, actual_cost_usd real)"));
                const qint64 now = QDateTime::currentSecsSinceEpoch();
                // First session has a billed actual cost; second falls back to its estimate.
                QVERIFY(q.exec(QStringLiteral("INSERT INTO sessions VALUES ('s1','','/tmp/proj-a','',%1,NULL,%2,'gpt-4',100,20,0.10,0.42)")
                                   .arg(now - 60).arg(now - 10)));
                QVERIFY(q.exec(QStringLiteral("INSERT INTO sessions VALUES ('s2','','/tmp/proj-b','',%1,NULL,%2,'claude',200,30,0.05,0)")
                                   .arg(now - 120).arg(now - 10)));
                QVERIFY(q.exec(QStringLiteral("INSERT INTO session_model_usage VALUES ('s1','gpt-4','openai',100,20,5,2,0.10,0.42,3)")));
                QVERIFY(q.exec(QStringLiteral("INSERT INTO session_model_usage VALUES ('s2','claude','anthropic',200,30,0,0,0.05,0,4)")));
                db.close();
            }
            QSqlDatabase::removeDatabase(conn);
        }

        auto makeKanbanDb = [](const QString &path, const QList<QPair<QString, QString>> &tasks) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile::remove(path);
            const QString conn = QStringLiteral("aium_test_hermes_kanban_%1")
                                     .arg(QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex()));
            {
                QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", conn);
                db.setDatabaseName(path);
                if (!db.open())
                    return false;
                QSqlQuery q(db);
                if (!q.exec("CREATE TABLE tasks (id text PRIMARY KEY, title text, body text, status text NOT NULL)"))
                    return false;
                int i = 0;
                for (const auto &t : tasks) {
                    QSqlQuery ins(db);
                    ins.prepare("INSERT INTO tasks (id, title, body, status) VALUES (?, ?, ?, ?)");
                    ins.addBindValue(QStringLiteral("t_%1").arg(++i));
                    ins.addBindValue(t.first);
                    ins.addBindValue(QStringLiteral("body"));
                    ins.addBindValue(t.second);
                    if (!ins.exec())
                        return false;
                }
                db.close();
            }
            QSqlDatabase::removeDatabase(conn);
            return true;
        };

        const QString legacyKanban = dir.filePath("kanban.db");
        QVERIFY(makeKanbanDb(legacyKanban, {
            {QStringLiteral("SECRET-LEGACY-TITLE"), QStringLiteral("running")},
            {QStringLiteral("done task"), QStringLiteral("done")},
            {QStringLiteral("archived task"), QStringLiteral("archived")},
        }));
        QVERIFY(makeKanbanDb(dir.filePath("kanban/boards/alpha/kanban.db"), {
            {QStringLiteral("SECRET-TASK-TITLE"), QStringLiteral("running")},
            {QStringLiteral("todo task"), QStringLiteral("todo")},
        }));
        QVERIFY(makeKanbanDb(dir.filePath("kanban/boards/beta/kanban.db"), {
            {QStringLiteral("in progress"), QStringLiteral("in_progress")},
        }));
        // Corrupt board database must be skipped without failing the provider.
        QDir().mkpath(dir.filePath("kanban/boards/broken"));
        QVERIFY(writeFile(dir.filePath("kanban/boards/broken/kanban.db"), "not a sqlite database at all"));

        ProviderConfig cfg;
        cfg.id = "hermes";
        cfg.type = "hermes";
        cfg.name = "Hermes Agent";
        cfg.options = QJsonObject{
            {"projectsDb", dir.filePath("missing-projects.db")},
            {"kanbanDb", legacyKanban},
        };
        HermesProvider p(cfg, nullptr);
        ProviderSnapshot snap;
        QString err;
        QVERIFY2(p.readLocalStats(stateDb, snap, err), qPrintable(err));
        QCOMPARE(snap.extras.value("activeTasks").toInt(), 3);
        QCOMPARE(snap.extras.value("activeAgents").toInt(), 2);
        // Daily cost: 0.42 (actual) + 0.05 (estimate fallback) = 0.47.
        QVERIFY(qAbs(snap.costToday - 0.47) < 1e-6);
        QVERIFY(qAbs(snap.costMonth - 0.47) < 1e-6);
        double dailyTotal = 0.0;
        for (const auto &dp : snap.daily)
            dailyTotal += dp.cost;
        QVERIFY(qAbs(dailyTotal - 0.47) < 1e-6);
        // Task titles/bodies are never exposed in the snapshot.
        const QByteArray snapJson = QJsonDocument(snap.toJson()).toJson();
        QVERIFY(!snapJson.contains("SECRET-TASK-TITLE"));
        QVERIFY(!snapJson.contains("SECRET-LEGACY-TITLE"));
    }

    void hermesDetectionRespectsConfiguredDbPath()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString customDb = dir.filePath("custom-hermes-state.db");
        QVERIFY(writeFile(customDb, "placeholder"));

        const QJsonObject custom = Detection::detectAll(customDb);
        const QJsonObject hermes = custom.value("hermes").toObject();
        QCOMPARE(hermes.value("localDbFound").toBool(), true);
        QCOMPARE(hermes.value("localDbPath").toString(), customDb);

        const QJsonObject missing = Detection::detectAll(dir.filePath("does-not-exist.db"));
        const QJsonObject hermesMissing = missing.value("hermes").toObject();
        QCOMPARE(hermesMissing.value("localDbFound").toBool(), false);
    }

    void localLogsLargeFixtureSecondPollUsesCache()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString projects = dir.filePath("projects");
        const QString cache = dir.filePath("cache");
        const int fileCount = 12;
        const int linesPerFile = 120;
        for (int f = 0; f < fileCount; ++f) {
            const QString month = QStringLiteral("%1").arg(f + 1, 2, 10, QLatin1Char('0'));
            QVERIFY(QDir().mkpath(projects + "/p" + month));
            QByteArray content;
            content.reserve(linesPerFile * 180);
            for (int i = 0; i < linesPerFile; ++i) {
                content += QStringLiteral(
                    "{\"type\":\"assistant\",\"timestamp\":\"2026-%1-15T10:%2:%3Z\","
                    "\"message\":{\"id\":\"msg-%4-%5\",\"model\":\"claude-sonnet-4\","
                    "\"usage\":{\"input_tokens\":10,\"output_tokens\":4,"
                    "\"cache_read_input_tokens\":2,\"cache_creation_input_tokens\":3}}}\n")
                    .arg(month)
                    .arg(i / 60, 2, 10, QLatin1Char('0'))
                    .arg(i % 60, 2, 10, QLatin1Char('0'))
                    .arg(f)
                    .arg(i)
                    .toUtf8();
            }
            QVERIFY(writeFile(projects + "/p" + month + "/session.jsonl", content));
        }
        ProviderConfig cfg;
        cfg.id = "claude-code";
        cfg.type = "claude-code";
        cfg.name = "Claude / Claude Code";
        cfg.options = QJsonObject{
            {"credentialsFile", dir.filePath("missing-credentials.json")},
            {"projectsDir", projects},
            {"cacheDir", cache},
        };
        ClaudeCodeProvider p(cfg, nullptr);
        QElapsedTimer timer;
        timer.start();
        const ProviderSnapshot first = runFetch(p);
        const qint64 firstMs = timer.elapsed();
        const qint64 expectedLines = qint64(fileCount) * linesPerFile;
        QCOMPARE(first.requests, expectedLines);
        QCOMPARE(first.inputTokens, expectedLines * 10);
        QCOMPARE(first.outputTokens, expectedLines * 4);
        QCOMPARE(first.cacheCreationTokens, expectedLines * 3);
        QCOMPARE(first.daily.size(), fileCount);

        timer.restart();
        const ProviderSnapshot second = runFetch(p);
        const qint64 secondMs = timer.elapsed();
        QCOMPARE(second.requests, expectedLines);
        QCOMPARE(second.inputTokens, first.inputTokens);
        QCOMPARE(second.cacheCreationTokens, first.cacheCreationTokens);
        qInfo() << "local log fixture" << expectedLines << "lines:" << firstMs << "ms first poll,"
                << secondMs << "ms cached poll";
        QVERIFY2(secondMs < 500, qPrintable(QStringLiteral("cached poll took %1 ms").arg(secondMs)));
    }

    void geminiExplicitlyUnavailable()
    {
        ProviderConfig cfg;
        cfg.id = "gemini";
        cfg.type = "gemini";
        cfg.name = "Gemini";
        GeminiProvider p(cfg, nullptr);
        ProviderSnapshot snap;
        bool called = false;
        p.fetch([&](const ProviderSnapshot &s) { snap = s; called = true; });
        QVERIFY(called);
        QCOMPARE(snap.confidence, QString("unavailable"));
        QVERIFY(snap.limits.isEmpty());
        QVERIFY(!snap.capabilities.usage);
        QVERIFY(!snap.unavailable.isEmpty());
    }
};

QTEST_MAIN(TestProviders)
#include "test_providers.moc"