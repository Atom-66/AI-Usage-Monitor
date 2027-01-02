#include "urlcatcher.h"
#include "test_loginflow.h"

#include "appcontroller.h"
#include "core/settings.h"

#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QtTest>

using namespace aium;

namespace {

struct EnvVar {
    QByteArray name;
    QByteArray old;
    bool had = false;
    explicit EnvVar(const char *n) : name(n)
    {
        had = qEnvironmentVariableIsSet(n);
        old = qgetenv(n);
    }
    void set(const QByteArray &value) { qputenv(name.constData(), value); }
    void unset() { qunsetenv(name.constData()); }
    ~EnvVar()
    {
        if (had)
            qputenv(name.constData(), old);
        else
            qunsetenv(name.constData());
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

QString b64url(const QByteArray &data)
{
    return QString::fromLatin1(data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

QString makeJwt(const QJsonObject &claims)
{
    const QJsonObject header{{"alg", "none"}, {"typ", "JWT"}};
    return b64url(QJsonDocument(header).toJson(QJsonDocument::Compact)) + "."
           + b64url(QJsonDocument(claims).toJson(QJsonDocument::Compact)) + ".sig";
}

QString makeIdToken(const QString &email, const QString &plan, const QString &account)
{
    return makeJwt(QJsonObject{
        {"email", email},
        {"exp", double(QDateTime::currentSecsSinceEpoch() + 3600)},
        {"https://api.openai.com/auth", QJsonObject{{"chatgpt_plan_type", plan},
                                                     {"chatgpt_account_id", account}}},
    });
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(data);
    f.close();
    return true;
}

quint16 freeLocalPort()
{
    QTcpServer probe;
    if (!probe.listen(QHostAddress::LocalHost, 0))
        return 0;
    return probe.serverPort();
}

QByteArray httpGetLocal(quint16 port, const QByteArray &target)
{
    QTcpSocket sock;
    QByteArray data;
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    auto finish = [&]() {
        data.append(sock.readAll());
        loop.quit();
    };
    QObject::connect(&sock, &QTcpSocket::connected, [&]() {
        sock.write("GET " + target + " HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n");
    });
    QObject::connect(&sock, &QTcpSocket::readyRead, [&]() { data.append(sock.readAll()); });
    QObject::connect(&sock, &QTcpSocket::disconnected, &loop, finish);
    QObject::connect(&sock, &QTcpSocket::errorOccurred, &loop, finish);
    QObject::connect(&timeout, &QTimer::timeout, &loop, finish);
    timeout.start(4000);
    sock.connectToHost(QStringLiteral("127.0.0.1"), port);
    loop.exec();
    return data;
}

QJsonObject baseConfig(const QString &codexAuthFile, const QString &mockBase, const QString &codexUsageUrl,
                       const QString &codexTokenUrl)
{
    return QJsonObject{
        {"language", "en"},
        {"theme", "dark"},
        {"refreshSeconds", 300},
        {"historyRetentionDays", 30},
        {"notificationsEnabled", false},
        {"onboardingComplete", true},
        {"warnThreshold", 60},
        {"highThreshold", 80},
        {"criticalThreshold", 95},
        {"providers", QJsonArray{
            QJsonObject{
                {"id", "opencode-go"}, {"type", "opencode-go"}, {"name", "OpenCode Go"},
                {"icon", "opencode"}, {"secretKey", "opencode-go-key"}, {"enabled", true},
                {"options", QJsonObject{
                    {"baseUrl", mockBase + "/zen/go/v1"},
                    {"consoleUrl", mockBase + "/console"},
                    {"keyFile", codexAuthFile + ".no-key"},
                    {"dbPath", codexAuthFile + ".no-stats.db"},
                }},
            },
            QJsonObject{
                {"id", "codex"}, {"type", "codex"}, {"name", "ChatGPT / Codex"},
                {"icon", "codex"}, {"secretKey", "codex-token"}, {"enabled", false},
                {"options", QJsonObject{
                    {"codexAuthSource", "none"},
                    {"authFile", codexAuthFile},
                    {"usageUrl", codexUsageUrl},
                    {"tokenUrl", codexTokenUrl},
                    {"sessionsDir", codexAuthFile + ".no-sessions"},
                }},
            },
        }},
    };
}

QJsonObject providerSnapshotFromController(const AppController &controller, const QString &providerId)
{
    const QJsonObject snap = QJsonDocument::fromJson(controller.snapshotJson().toUtf8()).object();
    for (const auto &pv : snap.value("providers").toArray()) {
        const QJsonObject p = pv.toObject();
        if (p.value("id").toString() == providerId)
            return p;
    }
    return {};
}

bool providerIsOnlineAuthorized(const AppController &controller, const QString &providerId)
{
    const QJsonObject p = providerSnapshotFromController(controller, providerId);
    return p.value("authStatus").toString() == QLatin1String("authorized")
           && p.value("connection").toString() == QLatin1String("online");
}

} // namespace

void TestLoginFlow::openCodeBrowserLoginStoresOAuthAndRefreshes()
{
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        EnvVar xdg("XDG_DATA_HOME");
        xdg.set(tmp.filePath("xdg").toUtf8());
        EnvVar envA("OPENCODE_GO_API_KEY"); envA.unset();
        EnvVar envB("OPENCODE_API_KEY"); envB.unset();
        EnvVar noBrowser("AIUM_OPENCODE_NO_BROWSER"); noBrowser.unset();
        EnvVar consoleEnv("AIUM_OPENCODE_CONSOLE_URL"); consoleEnv.unset();
        UrlCatcher catcher;
        QDesktopServices::setUrlHandler("http", &catcher, "handleUrl");

        MockHttp mock;
        QVERIFY(mock.start());
        int tokenPolls = 0;
        bool sawUsage = false;
        QString deviceCodeClient;
        QString deviceTokenClient;
        QString deviceTokenCode;
        mock.handler = [&](const MockHttp::Request &r) {
            if (r.method == "POST" && r.path == "/console/auth/device/code") {
                deviceCodeClient = r.form.value("client_id");
                if (r.form.value("supports_org_scope") != "true")
                    return mockJson(400, R"({"error":"invalid_request"})");
                return mockJson(200, R"({"device_code":"dev-code-1","user_code":"ABCD-EFGH","verification_uri_complete":"/console/device?user_code=ABCD-EFGH&client_id=opencode-cli","expires_in":60,"interval":1})");
            }
            if (r.method == "POST" && r.path == "/console/auth/device/token") {
                if (r.form.value("grant_type") == "urn:ietf:params:oauth:grant-type:device_code") {
                    deviceTokenCode = r.form.value("device_code");
                    deviceTokenClient = r.form.value("client_id");
                    ++tokenPolls;
                    if (tokenPolls == 1)
                        return mockJson(400, R"({"error":"authorization_pending"})");
                    return mockJson(200, R"({"access_token":"oc-access","refresh_token":"oc-refresh","expires_in":3600,"org_id":"org-1"})");
                }
                return mockJson(400, R"({"error":"unsupported_grant_type"})");
            }
            if (r.method == "GET" && r.path == "/zen/go/v1/usage") {
                if (r.headers.value("authorization") != "Bearer oc-access")
                    return mockJson(401, R"({"error":"unauthorized"})");
                sawUsage = true;
                return mockJson(200, R"({"usage":{"rolling":{"status":"ok","percent":17,"resetsAt":"2026-12-22T08:06:42.000Z"},
                    "weekly":{"status":"rate-limited","percent":100,"resetsAt":"2026-12-28T00:00:00.000Z"},
                    "monthly":{"status":"ok","percent":30,"resetsAt":"2027-01-17T14:50:44.000Z"}}})");
            }
            if (r.method == "GET" && r.path == "/zen/go/v1/models")
                return mockJson(200, R"({"data":[]})");
            return mockJson(404, "{}");
        };

        const QJsonObject cfg = baseConfig(tmp.filePath("codex-auth.json"), mock.url("").chopped(0),
                                            mock.url("/usage"), mock.url("/oauth/token"));
        // baseConfig joins baseUrl with paths; pass the server origin without trailing slash.
        QJsonObject cfg2 = cfg;
        QJsonArray providers = cfg2.value("providers").toArray();
        for (int i = 0; i < providers.size(); ++i) {
            QJsonObject p = providers[i].toObject();
            if (p.value("id").toString() == "opencode-go") {
                QJsonObject o = p.value("options").toObject();
                o.insert("baseUrl", mock.url("/zen/go/v1"));
                o.insert("consoleUrl", mock.url("/console"));
                p.insert("options", o);
                providers[i] = p;
            }
        }
        cfg2.insert("providers", providers);
        const QString configPath = tmp.filePath("config.json");
        QVERIFY(writeFile(configPath, QJsonDocument(cfg2).toJson(QJsonDocument::Compact)));

        EnvVar configEnv("AIUM_CONFIG"); configEnv.set(configPath.toUtf8());
        EnvVar dataEnv("AIUM_DATA_DIR"); dataEnv.set(tmp.filePath("data").toUtf8());
        EnvVar cacheEnv("AIUM_CACHE_DIR"); cacheEnv.set(tmp.filePath("cache").toUtf8());
        EnvVar secretsEnv("AIUM_ALLOW_MEMORY_SECRETS"); secretsEnv.set("1");
        // Never attach to an installed daemon on the user's session bus: an unset
        // DBUS_SESSION_BUS_ADDRESS still lets libdbus autolaunch find the real bus.
        EnvVar busEnv("DBUS_SESSION_BUS_ADDRESS");
        busEnv.set(QByteArrayLiteral("unix:path=") + QFile::encodeName(tmp.filePath("no-session-bus")));
        EnvVar forceLocalEnv("AIUM_FORCE_LOCAL"); forceLocalEnv.set("1");

        AppController controller;
        QTRY_VERIFY_WITH_TIMEOUT(controller.snapshotJson().contains("opencode-go"), 5000);
        QSignalSpy finished(&controller, &AppController::loginFinished);
        QCOMPARE(controller.startBrowserLogin("opencode-go", "bogus-type"),
                 QString("ERROR: no browser login for this provider"));
        QCOMPARE(controller.startBrowserLogin("opencode-go", "opencode-go"), QString("started"));
        // The live device endpoint returns a root-relative verification URI; the app must
        // resolve it against the console origin before opening the browser.
        QTRY_VERIFY_WITH_TIMEOUT(catcher.lastUrl.isValid(), 2000);
        QCOMPARE(catcher.lastUrl.toString(),
                 mock.url("/console/device?user_code=ABCD-EFGH&client_id=opencode-cli"));
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 10000);
        const QList<QVariant> args = finished.takeFirst();
        QCOMPARE(args.at(0).toBool(), true);
        QCOMPARE(args.at(1).toString(), QString("opencode-go"));
        QVERIFY(tokenPolls >= 2);
        QCOMPARE(deviceCodeClient, QString("opencode-cli"));
        QCOMPARE(deviceTokenClient, QString("opencode-cli"));
        QCOMPARE(deviceTokenCode, QString("dev-code-1"));
        QTRY_VERIFY_WITH_TIMEOUT(sawUsage, 5000);

        QTRY_VERIFY_WITH_TIMEOUT(providerIsOnlineAuthorized(controller, "opencode-go"), 6000);
        const QJsonObject oc = providerSnapshotFromController(controller, "opencode-go");
        QCOMPARE(oc.value("authStatus").toString(), QString("authorized"));
        QCOMPARE(oc.value("connection").toString(), QString("online"));
        QCOMPARE(oc.value("limits").toArray().size(), 3);
        QVERIFY(!controller.snapshotJson().contains("oc-access"));
        QVERIFY(!controller.snapshotJson().contains("oc-refresh"));
        QDesktopServices::unsetUrlHandler("http");
    }

void TestLoginFlow::openCodeBrowserLoginRejectsInsecureConsoleUrl()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    EnvVar xdg("XDG_DATA_HOME");
    xdg.set(tmp.filePath("xdg").toUtf8());
    EnvVar envA("OPENCODE_GO_API_KEY"); envA.unset();
    EnvVar envB("OPENCODE_API_KEY"); envB.unset();
    EnvVar noBrowser("AIUM_OPENCODE_NO_BROWSER"); noBrowser.unset();
    EnvVar consoleEnv("AIUM_OPENCODE_CONSOLE_URL"); consoleEnv.unset();
    UrlCatcher catcher;
    QDesktopServices::setUrlHandler("http", &catcher, "handleUrl");
    QDesktopServices::setUrlHandler("https", &catcher, "handleUrl");

    QJsonObject cfg = baseConfig(tmp.filePath("codex-auth.json"), QStringLiteral("http://127.0.0.1:9"),
                                 QStringLiteral("http://127.0.0.1:9/usage"),
                                 QStringLiteral("http://127.0.0.1:9/oauth/token"));
    QJsonArray providers = cfg.value("providers").toArray();
    for (int i = 0; i < providers.size(); ++i) {
        QJsonObject p = providers[i].toObject();
        if (p.value("id").toString() == "opencode-go") {
            QJsonObject o = p.value("options").toObject();
            o.insert("baseUrl", QStringLiteral("http://127.0.0.1:9/zen/go/v1"));
            o.insert("consoleUrl", QStringLiteral("http://example.com/console"));
            p.insert("options", o);
            providers[i] = p;
        }
    }
    cfg.insert("providers", providers);
    const QString configPath = tmp.filePath("config.json");
    QVERIFY(writeFile(configPath, QJsonDocument(cfg).toJson(QJsonDocument::Compact)));

    EnvVar configEnv("AIUM_CONFIG"); configEnv.set(configPath.toUtf8());
    EnvVar dataEnv("AIUM_DATA_DIR"); dataEnv.set(tmp.filePath("data").toUtf8());
    EnvVar cacheEnv("AIUM_CACHE_DIR"); cacheEnv.set(tmp.filePath("cache").toUtf8());
    EnvVar secretsEnv("AIUM_ALLOW_MEMORY_SECRETS"); secretsEnv.set("1");
    EnvVar busEnv("DBUS_SESSION_BUS_ADDRESS");
    busEnv.set(QByteArrayLiteral("unix:path=") + QFile::encodeName(tmp.filePath("no-session-bus")));
    EnvVar forceLocalEnv("AIUM_FORCE_LOCAL"); forceLocalEnv.set("1");

    AppController controller;
    QTRY_VERIFY_WITH_TIMEOUT(controller.snapshotJson().contains("opencode-go"), 5000);
    QSignalSpy finished(&controller, &AppController::loginFinished);

    // Plain http to a public host must be rejected before any request or browser.
    const QString res = controller.startBrowserLogin("opencode-go", "opencode-go");
    QVERIFY2(res.startsWith("ERROR:"), qPrintable(res));
    QVERIFY(!controller.daemonConnected());
    QVERIFY(!catcher.lastUrl.isValid());
    QTest::qWait(200);
    QCOMPARE(finished.count(), 0);

    // The same transport policy guards the generic base URL setter used by sign-in.
    const QString hermesRes = controller.startHermesLogin("opencode-go", "http://example.com/server");
    QVERIFY2(hermesRes.startsWith("ERROR:"), qPrintable(hermesRes));
    QVERIFY(!catcher.lastUrl.isValid());

    QDesktopServices::unsetUrlHandler("http");
    QDesktopServices::unsetUrlHandler("https");
}

void TestLoginFlow::openCodeBrowserLoginRejectsForeignVerificationUri()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    EnvVar xdg("XDG_DATA_HOME");
    xdg.set(tmp.filePath("xdg").toUtf8());
    EnvVar envA("OPENCODE_GO_API_KEY"); envA.unset();
    EnvVar envB("OPENCODE_API_KEY"); envB.unset();
    EnvVar noBrowser("AIUM_OPENCODE_NO_BROWSER"); noBrowser.unset();
    EnvVar consoleEnv("AIUM_OPENCODE_CONSOLE_URL"); consoleEnv.unset();

    UrlCatcher catcher;
    QDesktopServices::setUrlHandler("http", &catcher, "handleUrl");
    QDesktopServices::setUrlHandler("https", &catcher, "handleUrl");

    MockHttp mock;
    QVERIFY(mock.start());
    mock.handler = [&](const MockHttp::Request &r) {
        if (r.method == "POST" && r.path == "/console/auth/device/code") {
            return mockJson(200, R"({"device_code":"dev-code-1","user_code":"ABCD-EFGH","verification_uri_complete":"https://evil.example/device?user_code=ABCD-EFGH","expires_in":60,"interval":1})");
        }
        return mockJson(404, "{}");
    };

    QJsonObject cfg = baseConfig(tmp.filePath("codex-auth.json"), mock.url(""),
                                 mock.url("/usage"), mock.url("/oauth/token"));
    QJsonArray providers = cfg.value("providers").toArray();
    for (int i = 0; i < providers.size(); ++i) {
        QJsonObject p = providers[i].toObject();
        if (p.value("id").toString() == "opencode-go") {
            QJsonObject o = p.value("options").toObject();
            o.insert("baseUrl", mock.url("/zen/go/v1"));
            o.insert("consoleUrl", mock.url("/console"));
            p.insert("options", o);
            providers[i] = p;
        }
    }
    cfg.insert("providers", providers);
    const QString configPath = tmp.filePath("config.json");
    QVERIFY(writeFile(configPath, QJsonDocument(cfg).toJson(QJsonDocument::Compact)));

    EnvVar configEnv("AIUM_CONFIG"); configEnv.set(configPath.toUtf8());
    EnvVar dataEnv("AIUM_DATA_DIR"); dataEnv.set(tmp.filePath("data").toUtf8());
    EnvVar cacheEnv("AIUM_CACHE_DIR"); cacheEnv.set(tmp.filePath("cache").toUtf8());
    EnvVar secretsEnv("AIUM_ALLOW_MEMORY_SECRETS"); secretsEnv.set("1");
    EnvVar busEnv("DBUS_SESSION_BUS_ADDRESS");
    busEnv.set(QByteArrayLiteral("unix:path=") + QFile::encodeName(tmp.filePath("no-session-bus")));
    EnvVar forceLocalEnv("AIUM_FORCE_LOCAL"); forceLocalEnv.set("1");

    AppController controller;
    QTRY_VERIFY_WITH_TIMEOUT(controller.snapshotJson().contains("opencode-go"), 5000);
    QSignalSpy finished(&controller, &AppController::loginFinished);
    QCOMPARE(controller.startBrowserLogin("opencode-go", "opencode-go"), QString("started"));
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
    const QList<QVariant> args = finished.takeFirst();
    QCOMPARE(args.at(0).toBool(), false);
    QCOMPARE(args.at(1).toString(), QString("opencode-go"));
    QVERIFY2(args.at(2).toString().contains("invalid verification URL"), qPrintable(args.at(2).toString()));
    // The browser must never be opened for a verification URL on another host.
    QVERIFY(!catcher.lastUrl.isValid());
    QDesktopServices::unsetUrlHandler("http");
    QDesktopServices::unsetUrlHandler("https");
}

void TestLoginFlow::codexBrowserLoginPKCEStoresAppSessionAndRefreshes()
{
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        EnvVar xdg("XDG_DATA_HOME"); xdg.set(tmp.filePath("xdg").toUtf8());
        EnvVar codexHome("CODEX_HOME"); codexHome.set(tmp.filePath("codex-home").toUtf8());
        EnvVar noBrowser("AIUM_CODEX_NO_BROWSER"); noBrowser.unset();
        EnvVar authEntry("AIUM_CODEX_AUTH_URL"); authEntry.set("https://auth.openai.com/oauth/authorize");

        // Existing CLI auth must stay untouched when signing in to the app session.
        const QString cliAuthPath = tmp.filePath("codex-home/auth.json");
        const QByteArray cliAuthOriginal = R"({"auth_mode":"chatgpt","tokens":{"access_token":"cli-access","refresh_token":"cli-refresh"},"cli_marker":"keep"})";
        QVERIFY(writeFile(cliAuthPath, cliAuthOriginal));

        MockHttp mock;
        QVERIFY(mock.start());
        const quint16 callbackPort = freeLocalPort();
        QVERIFY(callbackPort > 0);
        EnvVar tokenEnv("AIUM_CODEX_TOKEN_URL"); tokenEnv.set(mock.url("/oauth/token").toUtf8());
        EnvVar portEnv("AIUM_CODEX_CALLBACK_PORT"); portEnv.set(QByteArray::number(callbackPort));

        const QString accessToken = makeJwt(QJsonObject{{"exp", double(QDateTime::currentSecsSinceEpoch() + 3600)},
                                                        {"sub", "app-access"}});
        const QString idToken = makeIdToken("web@example.com", "plus", "acct-web");
        int tokenExchanges = 0;
        QMap<QString, QString> exchangeForm;
        bool usageSeen = false;
        mock.handler = [&](const MockHttp::Request &r) {
            if (r.method == "POST" && r.path == "/oauth/token") {
                ++tokenExchanges;
                exchangeForm = r.form;
                return mockJson(200, QJsonDocument(QJsonObject{
                    {"access_token", accessToken},
                    {"refresh_token", "app-refresh-1"},
                    {"id_token", idToken},
                    {"expires_in", 3600},
                }).toJson(QJsonDocument::Compact));
            }
            if (r.method == "GET" && r.path == "/usage") {
                if (r.headers.value("authorization") != "Bearer " + accessToken
                    || r.headers.value("chatgpt-account-id") != "acct-web")
                    return mockJson(401, R"({"error":"unauthorized"})");
                usageSeen = true;
                return mockJson(200, R"({"plan_type":"plus","email":"web@example.com",
                    "rate_limit":{"primary_window":{"used_percent":23,"limit_window_seconds":18000,"reset_at":1797930000},
                                  "secondary_window":{"used_percent":51,"limit_window_seconds":604800,"reset_at":1798500000}},
                    "credits":{"has_credits":true,"balance":3.5},"rate_limit_reset_credits":{"available_count":2}})");
            }
            return mockJson(404, "{}");
        };

        const QJsonObject cfg = baseConfig(tmp.filePath("app-auth.json"), mock.url(""),
                                            mock.url("/usage"), mock.url("/oauth/token"));
        const QString configPath = tmp.filePath("config.json");
        QVERIFY(writeFile(configPath, QJsonDocument(cfg).toJson(QJsonDocument::Compact)));
        EnvVar configEnv("AIUM_CONFIG"); configEnv.set(configPath.toUtf8());
        EnvVar dataEnv("AIUM_DATA_DIR"); dataEnv.set(tmp.filePath("data").toUtf8());
        EnvVar cacheEnv("AIUM_CACHE_DIR"); cacheEnv.set(tmp.filePath("cache").toUtf8());
        EnvVar secretsEnv("AIUM_ALLOW_MEMORY_SECRETS"); secretsEnv.set("1");
        EnvVar busEnv("DBUS_SESSION_BUS_ADDRESS");
        busEnv.set(QByteArrayLiteral("unix:path=") + QFile::encodeName(tmp.filePath("no-session-bus")));
        EnvVar forceLocalEnv("AIUM_FORCE_LOCAL"); forceLocalEnv.set("1");

        UrlCatcher catcher;
        QDesktopServices::setUrlHandler("https", &catcher, "handleUrl");
        QSignalSpy urlSpy(&catcher, &UrlCatcher::urlOpened);

        AppController controller;
        QTRY_VERIFY_WITH_TIMEOUT(controller.snapshotJson().contains("codex"), 5000);
        QSignalSpy finished(&controller, &AppController::loginFinished);
        QCOMPARE(controller.startBrowserLogin("codex", "codex"), QString("started"));
        QTRY_VERIFY_WITH_TIMEOUT(urlSpy.count() > 0, 4000);
        const QUrl authorize = catcher.lastUrl;
        const QUrlQuery q(authorize);
        QCOMPARE(authorize.host(), QString("auth.openai.com"));
        QCOMPARE(authorize.path(), QString("/oauth/authorize"));
        QCOMPARE(q.queryItemValue("response_type"), QString("code"));
        QCOMPARE(q.queryItemValue("client_id"), QString("app_EMoamEEZ73f0CkXaXp7hrann"));
        QCOMPARE(q.queryItemValue("code_challenge_method"), QString("S256"));
        QVERIFY(!q.queryItemValue("code_challenge").isEmpty());
        QVERIFY(q.queryItemValue("scope").contains("offline_access"));
        QCOMPARE(q.queryItemValue("id_token_add_organizations"), QString("true"));
        QCOMPARE(q.queryItemValue("codex_cli_simplified_flow"), QString("true"));
        const QString redirect = q.queryItemValue("redirect_uri");
        QCOMPARE(redirect, QStringLiteral("http://localhost:%1/auth/callback").arg(callbackPort));
        const QString state = q.queryItemValue("state");
        QVERIFY(!state.isEmpty());

        // A forged/wrong-state callback must be rejected without exchanging anything.
        const QByteArray bad = httpGetLocal(callbackPort,
            QByteArray("/auth/callback?code=bad-code&state=wrong-state"));
        QVERIFY2(bad.startsWith("HTTP/1.1 400"), bad.constData());
        QCOMPARE(tokenExchanges, 0);
        QCOMPARE(finished.count(), 0);

        const QByteArray good = httpGetLocal(callbackPort,
            QByteArray("/auth/callback?code=code-123&state=") + state.toUtf8());
        QVERIFY2(good.startsWith("HTTP/1.1 200"), good.constData());
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 6000);
        const QList<QVariant> args = finished.takeFirst();
        QCOMPARE(args.at(0).toBool(), true);
        QCOMPARE(args.at(1).toString(), QString("codex"));
        QCOMPARE(tokenExchanges, 1);
        QCOMPARE(exchangeForm.value("grant_type"), QString("authorization_code"));
        QCOMPARE(exchangeForm.value("code"), QString("code-123"));
        QCOMPARE(exchangeForm.value("redirect_uri"), redirect);
        QCOMPARE(exchangeForm.value("client_id"), QString("app_EMoamEEZ73f0CkXaXp7hrann"));
        QVERIFY(!exchangeForm.value("code_verifier").isEmpty());

        QTRY_VERIFY_WITH_TIMEOUT(usageSeen, 6000);
        QTRY_VERIFY_WITH_TIMEOUT(providerIsOnlineAuthorized(controller, "codex"), 6000);
        const QJsonObject codex = providerSnapshotFromController(controller, "codex");
        QCOMPARE(codex.value("authStatus").toString(), QString("authorized"));
        QCOMPARE(codex.value("connection").toString(), QString("online"));
        QCOMPARE(codex.value("plan").toString(), QString("Plus"));
        QCOMPARE(codex.value("limits").toArray().size(), 2);
        QCOMPARE(codex.value("extras").toObject().value("authSource").toString(), QString("app"));
        QVERIFY(codex.value("lastSuccessAt").toString().length() > 0);
        QVERIFY(!controller.snapshotJson().contains(accessToken));
        QVERIFY(!controller.snapshotJson().contains("app-refresh-1"));

        // The CLI auth file was not modified by the in-app login.
        QFile cliFile(cliAuthPath);
        QVERIFY(cliFile.open(QIODevice::ReadOnly));
        QCOMPARE(cliFile.readAll(), cliAuthOriginal);
        QVERIFY(!QFileInfo::exists(tmp.filePath("app-auth.json")));
        QDesktopServices::unsetUrlHandler("https");
    }

void TestLoginFlow::activationSignals()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    EnvVar xdg("XDG_DATA_HOME"); xdg.set(tmp.filePath("xdg").toUtf8());
    EnvVar busEnv("DBUS_SESSION_BUS_ADDRESS");
    busEnv.set(QByteArrayLiteral("unix:path=") + QFile::encodeName(tmp.filePath("no-session-bus")));
    EnvVar forceLocalEnv("AIUM_FORCE_LOCAL"); forceLocalEnv.set("1");
    EnvVar secretsEnv("AIUM_ALLOW_MEMORY_SECRETS"); secretsEnv.set("1");
    EnvVar configEnv("AIUM_CONFIG"); configEnv.set(tmp.filePath("config.json").toUtf8());
    EnvVar dataEnv("AIUM_DATA_DIR"); dataEnv.set(tmp.filePath("data").toUtf8());
    EnvVar cacheEnv("AIUM_CACHE_DIR"); cacheEnv.set(tmp.filePath("cache").toUtf8());
    const QJsonObject cfg = baseConfig(tmp.filePath("codex-auth.json"), QStringLiteral("http://127.0.0.1:9"),
                                        QStringLiteral("http://127.0.0.1:9/usage"),
                                        QStringLiteral("http://127.0.0.1:9/oauth/token"));
    QVERIFY(writeFile(tmp.filePath("config.json"), QJsonDocument(cfg).toJson(QJsonDocument::Compact)));

    AppController controller;
    QSignalSpy settingsSpy(&controller, &AppController::settingsRequested);
    QSignalSpy wizardSpy(&controller, &AppController::wizardRequested);
    QSignalSpy showSpy(&controller, &AppController::showWindowRequested);

    controller.activateFromCommandLine({"--settings", "--settings-section", "1",
                                        "--settings-provider", "opencode-go", "--settings-advanced"});
    QCOMPARE(settingsSpy.count(), 1);
    const QList<QVariant> sargs = settingsSpy.takeFirst();
    QCOMPARE(sargs.at(0).toInt(), 1);
    QCOMPARE(sargs.at(1).toBool(), true);
    QCOMPARE(sargs.at(2).toString(), QString("opencode-go"));

    controller.activateFromCommandLine({"--settings", "--settings-section=0", "--settings-provider=codex"});
    QCOMPARE(settingsSpy.count(), 1);
    const QList<QVariant> sargs2 = settingsSpy.takeFirst();
    QCOMPARE(sargs2.at(0).toInt(), 0);
    QCOMPARE(sargs2.at(1).toBool(), false);
    QCOMPARE(sargs2.at(2).toString(), QString("codex"));

    controller.activateFromCommandLine({"--settings", "--settings-section", "3"});
    QCOMPARE(settingsSpy.count(), 1);
    const QList<QVariant> sargs3 = settingsSpy.takeFirst();
    QCOMPARE(sargs3.at(0).toInt(), 3);
    QCOMPARE(controller.appVersion(), QStringLiteral(AIUM_VERSION));
    QVERIFY(!controller.appVersion().isEmpty());

    controller.activateFromCommandLine({"--wizard"});
    QCOMPARE(wizardSpy.count(), 1);
    QCOMPARE(settingsSpy.count(), 0);

    controller.activateFromCommandLine({});
    QCOMPARE(showSpy.count(), 1);
}

QTEST_MAIN(TestLoginFlow)
#include "test_loginflow.moc"