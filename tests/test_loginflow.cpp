#include "urlcatcher.h"
#include "test_loginflow.h"

#include "appcontroller.h"
#include "core/settings.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusError>
#include <QDesktopServices>
#include <QColor>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QProcess>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <functional>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QSet>
#include <QJSValue>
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

struct PrivateBus {
    QProcess daemon;
    QString address;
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
        return !address.isEmpty();
    }
    ~PrivateBus()
    {
        QDBusConnection::disconnectFromBus(QStringLiteral("session"));
        daemon.terminate();
        if (!daemon.waitForFinished(2000))
            daemon.kill();
    }
};

struct SlowDaemonProcess {
    QProcess process;
    bool start(const QString &busAddress, int delayMs, bool errorMethods)
    {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), busAddress);
        process.setProcessEnvironment(env);
        QStringList args{QStringLiteral("--delay-ms"), QString::number(delayMs)};
        if (errorMethods)
            args << QStringLiteral("--error-methods");
        process.start(QStringLiteral(AIUM_SLOW_DAEMON_PATH), args);
        if (!process.waitForStarted(3000))
            return false;
        QByteArray out;
        for (int i = 0; i < 50 && !out.contains("READY"); ++i) {
            if (process.waitForReadyRead(200))
                out += process.readAllStandardOutput();
        }
        return out.contains("READY");
    }
    ~SlowDaemonProcess()
    {
        process.terminate();
        if (!process.waitForFinished(2000))
            process.kill();
    }
};

void writeIsolatedAppConfig(const QTemporaryDir &tmp)
{
    QJsonObject cfg{
        {"language", "en"},
        {"theme", "dark"},
        {"refreshSeconds", 3600},
        {"historyRetentionDays", 30},
        {"notificationsEnabled", false},
        {"onboardingComplete", true},
        {"providers", QJsonArray{
            QJsonObject{
                {"id", "disabled-provider"}, {"type", "openai"}, {"name", "Disabled"},
                {"enabled", false}, {"secretKey", "disabled-key"},
            },
        }},
    };
    writeFile(tmp.filePath("config.json"), QJsonDocument(cfg).toJson(QJsonDocument::Compact));
}

void isolateAppDirs(const QTemporaryDir &tmp)
{
    qputenv("AIUM_CONFIG", tmp.filePath("config.json").toUtf8());
    qputenv("AIUM_DATA_DIR", tmp.filePath("data").toUtf8());
    qputenv("AIUM_CACHE_DIR", tmp.filePath("cache").toUtf8());
    qputenv("AIUM_ALLOW_MEMORY_SECRETS", "1");
    qputenv("XDG_DATA_HOME", tmp.filePath("xdg").toUtf8());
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

void TestLoginFlow::slowDaemonCallsAreAsyncAndReportResults()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    PrivateBus bus;
    QVERIFY2(bus.start(), "could not start private dbus-daemon");

    EnvVar xdg("XDG_DATA_HOME");
    EnvVar configEnv("AIUM_CONFIG");
    EnvVar dataEnv("AIUM_DATA_DIR");
    EnvVar cacheEnv("AIUM_CACHE_DIR");
    EnvVar secretsEnv("AIUM_ALLOW_MEMORY_SECRETS");
    EnvVar busEnv("DBUS_SESSION_BUS_ADDRESS");
    EnvVar forceLocalEnv("AIUM_FORCE_LOCAL");
    forceLocalEnv.unset();
    busEnv.set(bus.address.toUtf8());
    QDBusConnection::disconnectFromBus(QStringLiteral("session"));
    QVERIFY2(QDBusConnection::sessionBus().isConnected(),
             qPrintable(QStringLiteral("private test bus not reachable: addr=%1 env=%2 err=%3")
                            .arg(bus.address, QString::fromLocal8Bit(qgetenv("DBUS_SESSION_BUS_ADDRESS")),
                                 QDBusConnection::sessionBus().lastError().message())));
    writeIsolatedAppConfig(tmp);
    isolateAppDirs(tmp);

    auto timedCall = [](std::function<void()> call) {
        QElapsedTimer timer;
        timer.start();
        call();
        return timer.elapsed();
    };

    // 1. Slow daemon: every call must return immediately and deliver results via signals.
    {
        SlowDaemonProcess slow;
        QVERIFY2(slow.start(bus.address, 250, false),
                 qPrintable(QString::fromUtf8(slow.process.readAllStandardError())));

        QElapsedTimer ctorTimer;
        ctorTimer.start();
        AppController controller;
        const qint64 ctorMs = ctorTimer.elapsed();
        QVERIFY2(ctorMs < 200, qPrintable(QStringLiteral("AppController constructor blocked %1 ms").arg(ctorMs)));
        QVERIFY(!controller.daemonConnected());

        QSignalSpy snapshotSpy(&controller, &AppController::snapshotChanged);
        QTRY_VERIFY_WITH_TIMEOUT(controller.daemonConnected()
                                     && controller.snapshotJson().contains(QStringLiteral("slowDaemon")),
                                 4000);
        QVERIFY(snapshotSpy.count() >= 1);

        QSignalSpy historySpy(&controller, &AppController::historyReady);
        QVERIFY2(timedCall([&]() { controller.history(30); }) < 150, "history() blocked the GUI thread");
        QCOMPARE(historySpy.count(), 0); // result must arrive asynchronously
        QTRY_COMPARE_WITH_TIMEOUT(historySpy.count(), 1, 4000);
        {
            const QList<QVariant> args = historySpy.takeFirst();
            QCOMPARE(args.at(0).toInt(), 30);
            QVERIFY(args.at(2).toString().isEmpty());
            QVERIFY(args.at(1).toString().contains(QStringLiteral("slowDaemon")));
        }

        QSignalSpy diagnosticsSpy(&controller, &AppController::diagnosticsReady);
        QVERIFY2(timedCall([&]() { controller.diagnostics(); }) < 150, "diagnostics() blocked the GUI thread");
        QCOMPARE(diagnosticsSpy.count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(diagnosticsSpy.count(), 1, 4000);
        {
            const QList<QVariant> args = diagnosticsSpy.takeFirst();
            QVERIFY(args.at(1).toString().isEmpty());
            QVERIFY(args.at(0).toString().contains(QStringLiteral("slowDaemon")));
        }

        QSignalSpy exportSpy(&controller, &AppController::exportHistoryFinished);
        const QString exportPath = tmp.filePath("export.json");
        QVERIFY2(timedCall([&]() { controller.exportHistory(30, exportPath); }) < 150,
                 "exportHistory() blocked the GUI thread");
        QCOMPARE(exportSpy.count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(exportSpy.count(), 1, 4000);
        {
            const QList<QVariant> args = exportSpy.takeFirst();
            QVERIFY(args.at(0).toBool());
            QVERIFY(args.at(1).toString().contains(exportPath));
        }

        QSignalSpy settingsSpy(&controller, &AppController::settingsSaveFinished);
        QVERIFY2(timedCall([&]() { controller.saveSettings(QStringLiteral("{\"language\":\"en\"}")); }) < 150,
                 "saveSettings() blocked the GUI thread");
        QCOMPARE(settingsSpy.count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(settingsSpy.count(), 1, 4000);
        {
            const QList<QVariant> args = settingsSpy.takeFirst();
            QVERIFY(args.at(0).toBool());
            QCOMPARE(args.at(1).toString(), QStringLiteral("OK"));
        }

        QSignalSpy secretSpy(&controller, &AppController::secretOperationFinished);
        QVERIFY2(timedCall([&]() { controller.setSecret(QStringLiteral("opencode-go"), QStringLiteral("s3cret")); }) < 150,
                 "setSecret() blocked the GUI thread");
        QCOMPARE(secretSpy.count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(secretSpy.count(), 1, 4000);
        {
            const QList<QVariant> args = secretSpy.takeFirst();
            QCOMPARE(args.at(0).toString(), QStringLiteral("setSecret"));
            QCOMPARE(args.at(1).toString(), QStringLiteral("opencode-go"));
            QVERIFY(args.at(2).toBool());
        }
        QVERIFY2(timedCall([&]() { controller.clearSecret(QStringLiteral("opencode-go")); }) < 150,
                 "clearSecret() blocked the GUI thread");
        QTRY_COMPARE_WITH_TIMEOUT(secretSpy.count(), 1, 4000);
        {
            const QList<QVariant> args = secretSpy.takeFirst();
            QCOMPARE(args.at(0).toString(), QStringLiteral("clearSecret"));
            QVERIFY(args.at(2).toBool());
        }

        QSignalSpy setupSpy(&controller, &AppController::setupInfoChanged);
        QVERIFY2(timedCall([&]() { controller.refreshSetupInfo(); }) < 150,
                 "refreshSetupInfo() blocked the GUI thread");
        QCOMPARE(setupSpy.count(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(setupSpy.count() >= 1, 4000);
    }
    QTRY_VERIFY_WITH_TIMEOUT(
        !QDBusConnection::sessionBus().interface()->isServiceRegistered(
            QStringLiteral("io.github.atom66.AIUsageMonitor")),
        3000);

    // 2. Daemon reports errors: results must surface errors instead of an empty {} fallback.
    {
        SlowDaemonProcess slow;
        QVERIFY2(slow.start(bus.address, 0, true),
                 qPrintable(QString::fromUtf8(slow.process.readAllStandardError())));
        AppController controller;
        QTRY_VERIFY_WITH_TIMEOUT(controller.daemonConnected(), 3000);

        QSignalSpy historySpy(&controller, &AppController::historyReady);
        controller.history(7);
        QTRY_COMPARE_WITH_TIMEOUT(historySpy.count(), 1, 3000);
        {
            const QList<QVariant> args = historySpy.takeFirst();
            QVERIFY(args.at(1).toString().isEmpty());
            QVERIFY(args.at(2).toString().contains(QStringLiteral("simulated history failure")));
            QVERIFY(args.at(2).toString() != QStringLiteral("{}"));
        }

        QSignalSpy diagnosticsSpy(&controller, &AppController::diagnosticsReady);
        controller.diagnostics();
        QTRY_COMPARE_WITH_TIMEOUT(diagnosticsSpy.count(), 1, 3000);
        {
            const QList<QVariant> args = diagnosticsSpy.takeFirst();
            QVERIFY(args.at(0).toString().isEmpty());
            QVERIFY(args.at(1).toString().contains(QStringLiteral("simulated diagnostics failure")));
        }

        QSignalSpy exportSpy(&controller, &AppController::exportHistoryFinished);
        controller.exportHistory(7, tmp.filePath("fail.json"));
        QTRY_COMPARE_WITH_TIMEOUT(exportSpy.count(), 1, 3000);
        {
            const QList<QVariant> args = exportSpy.takeFirst();
            QVERIFY(!args.at(0).toBool());
            QVERIFY(args.at(1).toString().startsWith(QStringLiteral("ERROR")));
        }

        QSignalSpy settingsSpy(&controller, &AppController::settingsSaveFinished);
        controller.saveSettings(QStringLiteral("{\"language\":\"en\"}"));
        QTRY_COMPARE_WITH_TIMEOUT(settingsSpy.count(), 1, 3000);
        {
            const QList<QVariant> args = settingsSpy.takeFirst();
            QVERIFY(!args.at(0).toBool());
            QVERIFY(args.at(1).toString().contains(QStringLiteral("simulated settings failure")));
        }

        QSignalSpy secretSpy(&controller, &AppController::secretOperationFinished);
        controller.setSecret(QStringLiteral("opencode-go"), QStringLiteral("x"));
        QTRY_COMPARE_WITH_TIMEOUT(secretSpy.count(), 1, 3000);
        {
            const QList<QVariant> args = secretSpy.takeFirst();
            QVERIFY(!args.at(2).toBool());
            QVERIFY(args.at(3).toString().contains(QStringLiteral("simulated secret failure")));
        }
    }
}

void TestLoginFlow::noDaemonCallsAreAsyncAndUseLocalBackend()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    EnvVar xdg("XDG_DATA_HOME");
    EnvVar configEnv("AIUM_CONFIG");
    EnvVar dataEnv("AIUM_DATA_DIR");
    EnvVar cacheEnv("AIUM_CACHE_DIR");
    EnvVar secretsEnv("AIUM_ALLOW_MEMORY_SECRETS");
    EnvVar busEnv("DBUS_SESSION_BUS_ADDRESS");
    EnvVar forceLocalEnv("AIUM_FORCE_LOCAL");
    forceLocalEnv.unset();
    busEnv.set(QByteArrayLiteral("unix:path=") + QFile::encodeName(tmp.filePath("no-session-bus")));
    QDBusConnection::disconnectFromBus(QStringLiteral("session"));
    writeIsolatedAppConfig(tmp);
    isolateAppDirs(tmp);

    QElapsedTimer ctorTimer;
    ctorTimer.start();
    AppController controller;
    const qint64 ctorMs = ctorTimer.elapsed();
    QVERIFY2(ctorMs < 200, qPrintable(QStringLiteral("AppController constructor blocked %1 ms without a daemon").arg(ctorMs)));
    QVERIFY(!controller.daemonConnected());
    QTRY_VERIFY_WITH_TIMEOUT(controller.snapshotJson().contains(QStringLiteral("disabled-provider")), 3000);

    auto timedCall = [](std::function<void()> call) {
        QElapsedTimer timer;
        timer.start();
        call();
        return timer.elapsed();
    };

    QSignalSpy historySpy(&controller, &AppController::historyReady);
    QVERIFY2(timedCall([&]() { controller.history(30); }) < 150, "local history() blocked the GUI thread");
    QCOMPARE(historySpy.count(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(historySpy.count(), 1, 2000);
    {
        const QList<QVariant> args = historySpy.takeFirst();
        QVERIFY(args.at(2).toString().isEmpty());
        QVERIFY(!args.at(1).toString().isEmpty());
        QVERIFY(args.at(1).toString().contains('{'));
    }

    QSignalSpy diagnosticsSpy(&controller, &AppController::diagnosticsReady);
    QVERIFY2(timedCall([&]() { controller.diagnostics(); }) < 150, "local diagnostics() blocked the GUI thread");
    QCOMPARE(diagnosticsSpy.count(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(diagnosticsSpy.count(), 1, 2000);
    {
        const QList<QVariant> args = diagnosticsSpy.takeFirst();
        QVERIFY(args.at(1).toString().isEmpty());
        QVERIFY(args.at(0).toString().contains(QStringLiteral("configPath")));
    }

    QSignalSpy exportSpy(&controller, &AppController::exportHistoryFinished);
    const QString exportPath = tmp.filePath("local-export.json");
    QVERIFY2(timedCall([&]() { controller.exportHistory(30, exportPath); }) < 150,
             "local exportHistory() blocked the GUI thread");
    QCOMPARE(exportSpy.count(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(exportSpy.count(), 1, 2000);
    {
        const QList<QVariant> args = exportSpy.takeFirst();
        QVERIFY(args.at(0).toBool());
        QVERIFY(args.at(1).toString().startsWith(QStringLiteral("OK: ")));
        QVERIFY(QFileInfo::exists(exportPath));
    }

    const QJsonObject snap = QJsonDocument::fromJson(controller.snapshotJson().toUtf8()).object();
    const QString settingsJson = QString::fromUtf8(
        QJsonDocument(snap.value("settings").toObject()).toJson(QJsonDocument::Compact));
    QSignalSpy settingsSpy(&controller, &AppController::settingsSaveFinished);
    QVERIFY2(timedCall([&]() { controller.saveSettings(settingsJson); }) < 150,
             "local saveSettings() blocked the GUI thread");
    QCOMPARE(settingsSpy.count(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(settingsSpy.count(), 1, 2000);
    QVERIFY(settingsSpy.takeFirst().at(0).toBool());

    QSignalSpy secretSpy(&controller, &AppController::secretOperationFinished);
    QVERIFY2(timedCall([&]() { controller.setSecret(QStringLiteral("disabled-provider"), QStringLiteral("k")); }) < 150,
             "local setSecret() blocked the GUI thread");
    QCOMPARE(secretSpy.count(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(secretSpy.count(), 1, 2000);
    QVERIFY(secretSpy.takeFirst().at(2).toBool());
}


class FakeUiController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString snapshotJson READ snapshotJson NOTIFY snapshotChanged)
    Q_PROPERTY(QString stringsJson READ stringsJson NOTIFY stringsChanged)
    Q_PROPERTY(QString providerTypesJson READ providerTypesJson NOTIFY snapshotChanged)
    Q_PROPERTY(QString setupInfoJson READ setupInfoJson NOTIFY setupInfoChanged)
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(bool darkMode READ darkMode NOTIFY themeChanged)
    Q_PROPERTY(bool daemonConnected READ daemonConnected NOTIFY connectionChanged)
    Q_PROPERTY(QString startupView READ startupView CONSTANT)
    Q_PROPERTY(int startupHistoryDays READ startupHistoryDays CONSTANT)
    Q_PROPERTY(QString startupProvider READ startupProvider CONSTANT)
    Q_PROPERTY(bool startMinimized READ startMinimized CONSTANT)
    Q_PROPERTY(bool startupWizard READ startupWizard CONSTANT)
    Q_PROPERTY(int startupSettingsSection READ startupSettingsSection CONSTANT)
    Q_PROPERTY(bool startupSettingsAdvanced READ startupSettingsAdvanced CONSTANT)
    Q_PROPERTY(QString startupSettingsProvider READ startupSettingsProvider CONSTANT)
public:
    int saveCalls = 0;
    int secretCalls = 0;
    int clearCalls = 0;
    int testCalls = 0;
    int diagCalls = 0;
    int useExistingCalls = 0;
    int historyCalls = 0;
    int lastHistoryDays = 0;
    QString lastSettingsJson;
    QString lastSecretId;
    QString lastSecretValue;
    QString lastTestId;
    QString snapshotJsonValue;
    QString stringsJsonValue;
    mutable int snapshotReadCount = 0;
    QString providerTypesJsonValue = QStringLiteral("{}");
    QString setupInfoJsonValue = QStringLiteral("{}");

    QString snapshotJson() const { ++snapshotReadCount; return snapshotJsonValue; }
    QString stringsJson() const { return stringsJsonValue; }
    QString providerTypesJson() const { return providerTypesJsonValue; }
    QString setupInfoJson() const { return setupInfoJsonValue; }
    QString appVersion() const { return QStringLiteral("0.0.0-test"); }
    bool darkMode() const { return true; }
    bool daemonConnected() const { return false; }
    QString startupView() const { return QString(); }
    int startupHistoryDays() const { return 30; }
    QString startupProvider() const { return QString(); }
    bool startMinimized() const { return false; }
    bool startupWizard() const { return false; }
    int startupSettingsSection() const { return 0; }
    bool startupSettingsAdvanced() const { return false; }
    QString startupSettingsProvider() const { return QString(); }
    void setSnapshotJson(const QString &json)
    {
        snapshotJsonValue = json;
        emit snapshotChanged();
    }
    void setStringsJson(const QString &json)
    {
        stringsJsonValue = json;
        emit stringsChanged();
    }
    void setProviderTypesJson(const QString &json)
    {
        providerTypesJsonValue = json;
        emit snapshotChanged();
    }

    Q_INVOKABLE void reload() {}
    Q_INVOKABLE void refreshAll() {}
    Q_INVOKABLE void triggerTrayActivation() {}
    Q_INVOKABLE void diagnostics() { ++diagCalls; }
    Q_INVOKABLE void history(int days) { ++historyCalls; lastHistoryDays = days; }
    Q_INVOKABLE QString exportHistoryDefault(int) { return QString(); }
    Q_INVOKABLE void clearSecret(const QString &) { ++clearCalls; }
    Q_INVOKABLE void useExistingAuth(const QString &) { ++useExistingCalls; }
    Q_INVOKABLE void disconnectProvider(const QString &) {}
    Q_INVOKABLE void addProvider(const QString &) {}
    Q_INVOKABLE void removeProvider(const QString &) {}
    Q_INVOKABLE void installComponent(const QString &) {}
    Q_INVOKABLE void startCliLogin(const QString &) {}
    Q_INVOKABLE void startHermesLogin(const QString &, const QString &) {}
    Q_INVOKABLE void startBrowserLogin(const QString &, const QString &) {}
    Q_INVOKABLE void cancelBrowserLogin() {}
    Q_INVOKABLE void saveSettings(const QString &json) { ++saveCalls; lastSettingsJson = json; }
    Q_INVOKABLE void setSecret(const QString &id, const QString &secret)
    {
        ++secretCalls;
        lastSecretId = id;
        lastSecretValue = secret;
    }
    Q_INVOKABLE void refreshProvider(const QString &id) { ++testCalls; lastTestId = id; }

public slots:
    void handleSaveSettings(const QVariant &obj)
    {
        ++saveCalls;
        QVariant plain = obj;
        if (obj.canConvert<QJSValue>())
            plain = obj.value<QJSValue>().toVariant();
        lastSettingsJson = QString::fromUtf8(QJsonDocument::fromVariant(plain).toJson(QJsonDocument::Compact));
    }
    void handleSetSecret(const QString &id, const QString &secret)
    {
        ++secretCalls;
        lastSecretId = id;
        lastSecretValue = secret;
    }
    void handleTestProvider(const QString &id) { ++testCalls; lastTestId = id; }
    void handleClearSecret(const QString &) { ++clearCalls; }
    void handleUseExistingAuth(const QString &) { ++useExistingCalls; }

signals:
    void diagnosticsReady(const QString &json, const QString &error);
    void historyReady(int days, const QString &json, const QString &error);
    void exportHistoryFinished(bool success, const QString &message);
    void settingsSaveFinished(bool success, const QString &message);
    void secretOperationFinished(const QString &operation, const QString &providerId,
                                 bool success, const QString &message);
    void providerOperationFinished(const QString &operation, const QString &providerId,
                                   bool success, const QString &message);
    void snapshotChanged();
    void stringsChanged();
    void setupInfoChanged();
    void themeChanged();
    void connectionChanged();
    void daemonError(const QString &operation, const QString &message);
};

static QVariantMap readJsonMap(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).toVariant().toMap();
}

static QVariantMap testThemeMap()
{
    return {
        {"bg", "#101419"}, {"card", "#1a2029"}, {"cardAlt", "#202733"},
        {"border", "#2c3644"}, {"text", "#eef2f7"}, {"muted", "#93a0b1"},
        {"accent", "#2f9e8f"}, {"green", "#27ae60"}, {"yellow", "#f1c40f"},
        {"orange", "#e67e22"}, {"red", "#e74c3c"}, {"track", "#2b3543"}
    };
}

static QObject *createViewFromQml(QQmlEngine &engine, FakeUiController &controller,
                                  const QString &qmlFile, const QVariantMap &initial,
                                  QString *error)
{
    engine.rootContext()->setContextProperty(QStringLiteral("controller"), &controller);
    const QString path = QStringLiteral(AIUM_SOURCE_DIR "/src/app/qml/") + qmlFile;
    QQmlComponent component(&engine, QUrl::fromLocalFile(path));
    if (component.status() != QQmlComponent::Ready) {
        *error = component.errorString();
        return nullptr;
    }
    QObject *obj = component.createWithInitialProperties(initial);
    if (!obj)
        *error = component.errorString();
    return obj;
}

static QVariantMap settingsFixture()
{
    const QString json = QStringLiteral(
        "{\"language\":\"en\",\"theme\":\"dark\",\"refreshSeconds\":300,"
        "\"historyRetentionDays\":90,\"warnThreshold\":60,\"highThreshold\":80,"
        "\"criticalThreshold\":95,\"notificationsEnabled\":true,"
        "\"exchangeRates\":{},\"onboardingComplete\":true,\"providers\":[{"
        "\"id\":\"p1\",\"type\":\"openai\",\"name\":\"Test Keys\",\"enabled\":true,"
        "\"refreshSeconds\":0,\"monthlyBudget\":0,\"budgetCurrency\":\"USD\","
        "\"lowBalanceThreshold\":0,\"notifications\":{},\"manualSubscription\":{},"
        "\"options\":{}}]}");
    return QJsonDocument::fromJson(json.toUtf8()).toVariant().toMap();
}

void TestLoginFlow::settingsValidationErrorSurfacesInQml()
{
    const QVariantMap strings = readJsonMap(QStringLiteral(AIUM_SOURCE_DIR "/i18n/en.json"));
    QVERIFY(!strings.isEmpty());
    FakeUiController controller;
    QQmlEngine engine;
    QVariantMap initial{
        {"theme", testThemeMap()}, {"strings", strings},
        {"settings", settingsFixture()},
        {"providerTypes", QVariantMap{{"openai", QVariantMap{{"name", "OpenAI"}}}}},
        {"providersData", QVariantList{}},
        {"setupInfo", QVariantMap{}}
    };
    QString qmlError;
    QScopedPointer<QObject> view(createViewFromQml(engine, controller, QStringLiteral("SettingsView.qml"),
                                                  initial, &qmlError));
    QVERIFY2(view, qPrintable(qmlError));
    QVERIFY(QObject::connect(view.data(), SIGNAL(saveSettings(QVariant)),
                             &controller, SLOT(handleSaveSettings(QVariant))));
    QVERIFY(QObject::connect(view.data(), SIGNAL(setSecret(QString, QString)),
                             &controller, SLOT(handleSetSecret(QString, QString))));
    QVERIFY(QObject::connect(view.data(), SIGNAL(testProvider(QString)),
                             &controller, SLOT(handleTestProvider(QString))));
    QVERIFY(QObject::connect(view.data(), SIGNAL(clearSecret(QString)),
                             &controller, SLOT(handleClearSecret(QString))));

    auto *warn = view->findChild<QObject *>(QStringLiteral("warnField"));
    auto *high = view->findChild<QObject *>(QStringLiteral("highField"));
    auto *crit = view->findChild<QObject *>(QStringLiteral("critField"));
    auto *budget = view->findChild<QObject *>(QStringLiteral("provBudgetField"));
    auto *secret = view->findChild<QObject *>(QStringLiteral("secretField"));
    auto *generalStatus = view->findChild<QObject *>(QStringLiteral("generalStatusLabel"));
    auto *secretStatus = view->findChild<QObject *>(QStringLiteral("secretStatusLabel"));
    QVERIFY(warn && high && crit && budget && secret && generalStatus && secretStatus);

    // Invalid threshold order must be rejected in the UI and never sent to the controller.
    warn->setProperty("text", "80");
    high->setProperty("text", "60");
    crit->setProperty("text", "95");
    QVERIFY(QMetaObject::invokeMethod(view.data(), "saveGeneral"));
    QCOMPARE(controller.saveCalls, 0);
    QVERIFY(generalStatus->property("text").toString().contains(QStringLiteral("Thresholds")));
    QVERIFY(generalStatus->property("text").toString() != QStringLiteral("Settings saved."));
    QVERIFY(view->property("generalStatusIsError").toBool());

    // Valid values are saved and the real controller result is displayed.
    warn->setProperty("text", "60");
    high->setProperty("text", "80");
    crit->setProperty("text", "95");
    QVERIFY(QMetaObject::invokeMethod(view.data(), "saveGeneral"));
    QCOMPARE(controller.saveCalls, 1);
    const QJsonObject saved = QJsonDocument::fromJson(controller.lastSettingsJson.toUtf8()).object();
    QCOMPARE(saved.value("warnThreshold").toInt(), 60);
    QCOMPARE(saved.value("highThreshold").toInt(), 80);
    QCOMPARE(saved.value("criticalThreshold").toInt(), 95);
    emit controller.settingsSaveFinished(true, QStringLiteral("OK"));
    QCOMPARE(generalStatus->property("text").toString(), QStringLiteral("Settings saved."));
    QVERIFY(!view->property("generalStatusIsError").toBool());

    // Save errors are reported honestly instead of a fake success.
    QVERIFY(QMetaObject::invokeMethod(view.data(), "saveGeneral"));
    emit controller.settingsSaveFinished(false, QStringLiteral("ERROR: disk full"));
    QVERIFY(generalStatus->property("text").toString().contains(QStringLiteral("disk full")));
    QVERIFY(generalStatus->property("text").toString() != QStringLiteral("Settings saved."));
    QVERIFY(view->property("generalStatusIsError").toBool());

    // Provider validation blocks invalid amounts; dates are validated as well.
    budget->setProperty("text", "-5");
    QVERIFY(QMetaObject::invokeMethod(view.data(), "doSaveAndTest"));
    QCOMPARE(controller.saveCalls, 2);
    QCOMPARE(controller.secretCalls, 0);
    QVERIFY(secretStatus->property("text").toString().contains(QStringLiteral("Monthly budget")));
    QVERIFY(view->property("secretStatusIsError").toBool());
    budget->setProperty("text", "10");
    auto *renews = view->findChild<QObject *>(QStringLiteral("msRenewsField"));
    QVERIFY(renews);
    renews->setProperty("text", "2026-13-40");
    QVERIFY(QMetaObject::invokeMethod(view.data(), "doSaveAndTest"));
    QCOMPARE(controller.saveCalls, 2);
    QVERIFY(secretStatus->property("text").toString().contains(QStringLiteral("valid date")));
    renews->setProperty("text", "");
    auto *rates = view->findChild<QObject *>(QStringLiteral("ratesField"));
    QVERIFY(rates);
    rates->setProperty("text", "EUR=abc");
    QVERIFY(QMetaObject::invokeMethod(view.data(), "saveGeneral"));
    QCOMPARE(controller.saveCalls, 2);
    QVERIFY(generalStatus->property("text").toString().contains(QStringLiteral("Invalid exchange rate")));
    rates->setProperty("text", "");

    // A secret storage failure must stay visible and must not be replaced by testing/saved messages.
    secret->setProperty("text", "sk-test");
    QVERIFY(QMetaObject::invokeMethod(view.data(), "doSaveAndTest"));
    QCOMPARE(controller.saveCalls, 3);
    QCOMPARE(controller.secretCalls, 1);
    QCOMPARE(controller.lastSecretValue, QStringLiteral("sk-test"));
    QCOMPARE(secret->property("text").toString(), QString());
    emit controller.secretOperationFinished(QStringLiteral("setSecret"), QStringLiteral("p1"), false,
                                            QStringLiteral("ERROR: wallet refused"));
    emit controller.settingsSaveFinished(true, QStringLiteral("OK"));
    QCOMPARE(controller.testCalls, 0);
    QVERIFY(secretStatus->property("text").toString().contains(QStringLiteral("wallet refused")));
    QVERIFY(secretStatus->property("text").toString() != QStringLiteral("Testing connection…"));
    QVERIFY(view->property("secretStatusIsError").toBool());
    QVERIFY(!view->property("testing").toBool());

    // With a stored key the test starts only after both save and secret succeeded.
    secret->setProperty("text", "sk-good");
    QVERIFY(QMetaObject::invokeMethod(view.data(), "doSaveAndTest"));
    QCOMPARE(controller.secretCalls, 2);
    emit controller.settingsSaveFinished(true, QStringLiteral("OK"));
    QCOMPARE(controller.testCalls, 0);
    emit controller.secretOperationFinished(QStringLiteral("setSecret"), QStringLiteral("p1"), true,
                                            QStringLiteral("OK"));
    QCOMPARE(controller.testCalls, 1);
    QCOMPARE(controller.lastTestId, QStringLiteral("p1"));
    QCOMPARE(secretStatus->property("text").toString(), QStringLiteral("Testing connection…"));

    // Diagnostics: loading state / spinner, data, error and empty states, refresh on snapshot change.
    auto *diagBusy = view->findChild<QObject *>(QStringLiteral("diagBusy"));
    auto *diagError = view->findChild<QObject *>(QStringLiteral("diagErrorLabel"));
    auto *diagEmpty = view->findChild<QObject *>(QStringLiteral("diagEmptyLabel"));
    auto *diagLoadingLabel = view->findChild<QObject *>(QStringLiteral("diagLoadingLabel"));
    QVERIFY(diagBusy && diagError && diagEmpty && diagLoadingLabel);
    view->setProperty("section", 2);
    QCOMPARE(controller.diagCalls, 1);
    QVERIFY(view->property("diagLoading").toBool());
    QVERIFY(diagBusy->property("visible").toBool());
    QVERIFY(diagBusy->property("running").toBool());
    QVERIFY(diagLoadingLabel->property("visible").toBool());
    emit controller.diagnosticsReady(QStringLiteral("{\"version\":\"1.0\"}"), QString());
    QVERIFY(!view->property("diagLoading").toBool());
    QVERIFY(view->property("diagHasData").toBool());
    QVERIFY(view->property("diagText").toString().contains(QStringLiteral("version")));
    QVERIFY(!diagBusy->property("visible").toBool());
    QVERIFY(!diagEmpty->property("visible").toBool());

    // Re-entering diagnostics always refreshes; errors surface separately from data.
    view->setProperty("section", 0);
    view->setProperty("section", 2);
    QCOMPARE(controller.diagCalls, 2);
    QVERIFY(view->property("diagLoading").toBool());
    emit controller.diagnosticsReady(QString(), QStringLiteral("daemon timeout"));
    QVERIFY(!view->property("diagLoading").toBool());
    QVERIFY(!view->property("diagHasData").toBool());
    QVERIFY(diagError->property("text").toString().contains(QStringLiteral("daemon timeout")));
    QVERIFY(diagError->property("visible").toBool());

    QVERIFY(QMetaObject::invokeMethod(view.data(), "runDiagnostics"));
    QCOMPARE(controller.diagCalls, 3);
    emit controller.diagnosticsReady(QStringLiteral("{}"), QString());
    QVERIFY(!view->property("diagHasData").toBool());
    QVERIFY(diagEmpty->property("visible").toBool());
    QVERIFY(diagEmpty->property("text").toString().contains(QStringLiteral("No diagnostics data")));

    // Snapshot changes refresh diagnostics while the diagnostics tab is open (non-blocking request).
    view->setProperty("providersData", QVariantList{QVariantMap{{"id", "p2"}}});
    QCOMPARE(controller.diagCalls, 4);
}

void TestLoginFlow::wizardSecretErrorIsShownAndBlocksTest()
{
    const QVariantMap strings = readJsonMap(QStringLiteral(AIUM_SOURCE_DIR "/i18n/en.json"));
    QVERIFY(!strings.isEmpty());
    FakeUiController controller;
    QQmlEngine engine;
    QVariantMap initial{
        {"theme", testThemeMap()}, {"strings", strings},
        {"settings", settingsFixture()},
        {"providerTypes", QVariantMap{{"openai", QVariantMap{{"name", "OpenAI"}}}}},
        {"providersData", QVariantList{}},
        {"setupInfo", QVariantMap{}},
        {"visible", true}
    };
    QString qmlError;
    QScopedPointer<QObject> view(createViewFromQml(engine, controller, QStringLiteral("WizardView.qml"),
                                                  initial, &qmlError));
    QVERIFY2(view, qPrintable(qmlError));
    QVERIFY(QObject::connect(view.data(), SIGNAL(saveSettings(QVariant)),
                             &controller, SLOT(handleSaveSettings(QVariant))));
    QVERIFY(QObject::connect(view.data(), SIGNAL(setSecret(QString, QString)),
                             &controller, SLOT(handleSetSecret(QString, QString))));
    QVERIFY(QObject::connect(view.data(), SIGNAL(testProvider(QString)),
                             &controller, SLOT(handleTestProvider(QString))));

    auto messageFor = [&](const QString &id) {
        QVariant ret;
        QMetaObject::invokeMethod(view.data(), "messageFor", Q_RETURN_ARG(QVariant, ret),
                                  Q_ARG(QVariant, QVariant(id)));
        return ret.toString();
    };
    auto messageIsError = [&](const QString &id) {
        QVariant ret;
        QMetaObject::invokeMethod(view.data(), "messageIsError", Q_RETURN_ARG(QVariant, ret),
                                  Q_ARG(QVariant, QVariant(id)));
        return ret.toBool();
    };

    // Empty key is rejected with a localized validation message and no controller calls.
    QMetaObject::invokeMethod(view.data(), "connectWithKey",
                              Q_ARG(QVariant, QVariant(QStringLiteral("p1"))),
                              Q_ARG(QVariant, QVariant(QString())),
                              Q_ARG(QVariant, QVariant(true)));
    QCOMPARE(controller.saveCalls, 0);
    QCOMPARE(controller.secretCalls, 0);
    QCOMPARE(controller.testCalls, 0);
    QVERIFY(messageFor(QStringLiteral("p1")).contains(QStringLiteral("Enter an API key")));
    QVERIFY(messageIsError(QStringLiteral("p1")));

    // Secret storage failure is shown in the wizard and prevents the connection test.
    QMetaObject::invokeMethod(view.data(), "connectWithKey",
                              Q_ARG(QVariant, QVariant(QStringLiteral("p1"))),
                              Q_ARG(QVariant, QVariant(QStringLiteral("sk-wizard"))),
                              Q_ARG(QVariant, QVariant(true)));
    QCOMPARE(controller.saveCalls, 1);
    QCOMPARE(controller.secretCalls, 1);
    QCOMPARE(controller.lastSecretValue, QStringLiteral("sk-wizard"));
    emit controller.secretOperationFinished(QStringLiteral("setSecret"), QStringLiteral("p1"), false,
                                            QStringLiteral("ERROR: secret service unavailable"));
    emit controller.settingsSaveFinished(true, QStringLiteral("OK"));
    QCOMPARE(controller.testCalls, 0);
    QVERIFY(messageFor(QStringLiteral("p1")).contains(QStringLiteral("secret service unavailable")));
    QVERIFY(messageIsError(QStringLiteral("p1")));
    QVERIFY(!view->property("pendingConnect").toBool());

    // Successful save + secret starts the test and shows its result.
    QMetaObject::invokeMethod(view.data(), "connectWithKey",
                              Q_ARG(QVariant, QVariant(QStringLiteral("p1"))),
                              Q_ARG(QVariant, QVariant(QStringLiteral("sk-wizard"))),
                              Q_ARG(QVariant, QVariant(true)));
    QCOMPARE(controller.saveCalls, 2);
    QCOMPARE(controller.secretCalls, 2);
    emit controller.settingsSaveFinished(true, QStringLiteral("OK"));
    QCOMPARE(controller.testCalls, 0);
    emit controller.secretOperationFinished(QStringLiteral("setSecret"), QStringLiteral("p1"), true,
                                            QStringLiteral("OK"));
    QCOMPARE(controller.testCalls, 1);
    QVERIFY(!messageIsError(QStringLiteral("p1")));
    emit controller.providerOperationFinished(QStringLiteral("refreshProvider"), QStringLiteral("p1"), false,
                                              QStringLiteral("ERROR: refused"));
    QVERIFY(messageFor(QStringLiteral("p1")).contains(QStringLiteral("refused")));
    QVERIFY(messageIsError(QStringLiteral("p1")));

    // Hermes validation: token without server URL is rejected in the wizard.
    QMetaObject::invokeMethod(view.data(), "connectHermes",
                              Q_ARG(QVariant, QVariant(QString())),
                              Q_ARG(QVariant, QVariant(QStringLiteral("tok"))));
    QVERIFY(messageFor(QStringLiteral("hermes")).contains(QStringLiteral("Server URL is required")));
    QVERIFY(messageIsError(QStringLiteral("hermes")));
}

void TestLoginFlow::mainCountdownRefreshMalformedSnapshotAndStatusColors()
{
    const QVariantMap strings = readJsonMap(QStringLiteral(AIUM_SOURCE_DIR "/i18n/en.json"));
    QVERIFY(!strings.isEmpty());
    const QString stringsJson = QString::fromUtf8(
        QJsonDocument::fromVariant(strings).toJson(QJsonDocument::Compact));

    const QString resetsAt = QDateTime::currentDateTimeUtc().addSecs(45).toString(Qt::ISODate);
    const QString renewsAt = QDateTime::currentDateTimeUtc().addSecs(50).toString(Qt::ISODate);
    QJsonObject limit{
        {"id", "limit1"}, {"name", "Weekly limit"}, {"percent", 10.0}, {"remaining", 90.0},
        {"used", 10.0}, {"hasPercent", true}, {"hasUsed", true}, {"hasRemaining", true},
        {"unit", "percent"}, {"confidence", "live"}, {"resetsAt", resetsAt}
    };
    QJsonObject subscription{
        {"name", "Pro"}, {"price", 20.0}, {"currency", "USD"}, {"billingPeriod", "monthly"},
        {"hasPrice", true}, {"renewsAt", renewsAt}, {"status", "active"}, {"source", "manual"}
    };
    QJsonObject provider{
        {"id", "p1"}, {"type", "openai"}, {"name", "Test Keys"}, {"enabled", true},
        {"configured", true}, {"connection", "online"}, {"authStatus", "authorized"},
        {"limits", QJsonArray{limit}}, {"subscription", subscription}
    };
    QJsonObject settings{{"warnThreshold", 60}, {"highThreshold", 80}, {"criticalThreshold", 95}};
    QJsonObject snapshot{{"providers", QJsonArray{provider}}, {"settings", settings}, {"subscriptions", QJsonObject{}}};
    const QString snapshotJson = QString::fromUtf8(QJsonDocument(snapshot).toJson(QJsonDocument::Compact));

    FakeUiController controller;
    controller.snapshotJsonValue = snapshotJson;
    controller.stringsJsonValue = stringsJson;
    controller.providerTypesJsonValue = QStringLiteral("{\"openai\":{\"name\":\"OpenAI\"}}");

    QQmlEngine engine;
    QString qmlError;
    QScopedPointer<QObject> view(createViewFromQml(engine, controller, QStringLiteral("Main.qml"),
                                                  QVariantMap{{"countdownIntervalMs", 60}}, &qmlError));
    QVERIFY2(view, qPrintable(qmlError));
    QVERIFY(QMetaObject::invokeMethod(view.data(), "show"));

    auto *statusLabel = view->findChild<QObject *>(QStringLiteral("statusMessageLabel"));
    QVERIFY(statusLabel);
    QObject *usageViewObj = nullptr;
    for (QObject *o : view->findChildren<QObject *>()) {
        if (QString::fromLatin1(o->metaObject()->className()).startsWith(QStringLiteral("UsageView_QMLTYPE"))) {
            usageViewObj = o;
            break;
        }
    }
    QVERIFY(usageViewObj);
    QCOMPARE(usageViewObj->property("countdownTick").toInt(), 0);
    const int readsBefore = controller.snapshotReadCount;

    // The refresh timer bumps the shared countdown tick without re-reading or changing the snapshot.
    QTRY_VERIFY_WITH_TIMEOUT(view->property("countdownTick").toInt() >= 2, 2000);
    QCOMPARE(usageViewObj->property("countdownTick").toInt(), view->property("countdownTick").toInt());
    QVERIFY(controller.snapshotJsonValue == snapshotJson);
    QCOMPARE(controller.snapshotReadCount, readsBefore);

    // Malformed snapshot JSON must not throw or blank the previous data.
    controller.setSnapshotJson(QStringLiteral("{not valid json"));
    QTRY_VERIFY_WITH_TIMEOUT(view->property("snapshotError").toBool(), 1000);
    QCOMPARE(statusLabel->property("text").toString(),
             strings.value(QStringLiteral("snapshotInvalid")).toString());
    QVERIFY(view->property("statusIsError").toBool());
    QCOMPARE(statusLabel->property("color").value<QColor>(), QColor(QStringLiteral("#e74c3c")));
    QVariant configured;
    QVERIFY(QMetaObject::invokeMethod(view.data(), "configuredCount", Q_RETURN_ARG(QVariant, configured)));
    QCOMPARE(configured.toInt(), 1);
    const QString afterText = statusLabel->property("text").toString();

    // Malformed provider types payload is ignored while a valid snapshot still updates.
    controller.providerTypesJsonValue = QStringLiteral("{broken");
    QJsonObject provider2 = provider;
    provider2["id"] = QStringLiteral("p2");
    QJsonObject snapshot2{{"providers", QJsonArray{provider, provider2}}, {"settings", settings}, {"subscriptions", QJsonObject{}}};
    controller.setSnapshotJson(QString::fromUtf8(QJsonDocument(snapshot2).toJson(QJsonDocument::Compact)));
    QTRY_COMPARE_WITH_TIMEOUT(configured.toInt(), 1, 200);
    QVERIFY(QMetaObject::invokeMethod(view.data(), "configuredCount", Q_RETURN_ARG(QVariant, configured)));
    QTRY_COMPARE_WITH_TIMEOUT(configured.toInt(), 2, 1000);
    QVERIFY(!view->property("snapshotError").toBool());
    QCOMPARE(statusLabel->property("text").toString(), QString());

    // Malformed translation JSON keeps the previous language table instead of throwing.
    controller.setStringsJson(QStringLiteral("{bad"));
    QTRY_VERIFY_WITH_TIMEOUT(view->property("stringsError").toBool(), 1000);
    QVariant translated;
    QVERIFY(QMetaObject::invokeMethod(view.data(), "t", Q_RETURN_ARG(QVariant, translated),
                                      Q_ARG(QVariant, QVariant(QStringLiteral("settingsSaved")))));
    QCOMPARE(translated.toString(), QStringLiteral("Settings saved."));

    // Status colors follow the message kind: success green, error red, progress muted.
    const QColor green(QStringLiteral("#27ae60"));
    const QColor red(QStringLiteral("#e74c3c"));
    const QColor muted(QStringLiteral("#93a0b1"));
    emit controller.secretOperationFinished(QStringLiteral("setSecret"), QStringLiteral("p1"), true,
                                            QStringLiteral("OK"));
    QCOMPARE(statusLabel->property("text").toString(), QStringLiteral("Key stored securely."));
    QVERIFY(!view->property("statusIsError").toBool());
    QCOMPARE(statusLabel->property("color").value<QColor>(), green);

    emit controller.settingsSaveFinished(true, QStringLiteral("OK"));
    QCOMPARE(statusLabel->property("text").toString(), QStringLiteral("Settings saved."));
    QVERIFY(!view->property("statusIsError").toBool());
    QCOMPARE(statusLabel->property("color").value<QColor>(), green);

    emit controller.secretOperationFinished(QStringLiteral("useExistingAuth"), QStringLiteral("p1"), true,
                                            QStringLiteral("OK"));
    QCOMPARE(statusLabel->property("text").toString(), QStringLiteral("Existing authorization imported."));
    QCOMPARE(statusLabel->property("color").value<QColor>(), green);

    emit controller.secretOperationFinished(QStringLiteral("clearSecret"), QStringLiteral("p1"), true, QStringLiteral("OK"));
    QCOMPARE(statusLabel->property("text").toString(), QStringLiteral("Stored key cleared."));
    QCOMPARE(statusLabel->property("color").value<QColor>(), green);

    emit controller.secretOperationFinished(QStringLiteral("setSecret"), QStringLiteral("p1"), false,
                                            QStringLiteral("ERROR: wallet refused"));
    QVERIFY(statusLabel->property("text").toString().contains(QStringLiteral("wallet refused")));
    QVERIFY(view->property("statusIsError").toBool());
    QCOMPARE(statusLabel->property("color").value<QColor>(), red);

    emit controller.settingsSaveFinished(false, QStringLiteral("ERROR: disk full"));
    QVERIFY(statusLabel->property("text").toString().contains(QStringLiteral("disk full")));
    QVERIFY(view->property("statusIsError").toBool());
    QCOMPARE(statusLabel->property("color").value<QColor>(), red);

    emit controller.daemonError(QStringLiteral("saveSettings"), QStringLiteral("ERROR: daemon down"));
    QVERIFY(statusLabel->property("text").toString().contains(QStringLiteral("daemon down")));
    QCOMPARE(statusLabel->property("color").value<QColor>(), red);

    QVERIFY(QMetaObject::invokeMethod(view.data(), "setStatus", Q_ARG(QVariant, QVariant(QStringLiteral("Saving…"))),
                                      Q_ARG(QVariant, QVariant(false)), Q_ARG(QVariant, QVariant(true))));
    QCOMPARE(statusLabel->property("color").value<QColor>(), muted);
}

void TestLoginFlow::providerRowCountdownFollowsTick()
{
    const QVariantMap strings = readJsonMap(QStringLiteral(AIUM_SOURCE_DIR "/i18n/en.json"));
    const QString resetsAt = QDateTime::currentDateTimeUtc().addSecs(45).toString(Qt::ISODate);
    const QString renewsAt = QDateTime::currentDateTimeUtc().addSecs(50).toString(Qt::ISODate);
    QVariantMap subscription{
        {"name", "Pro"}, {"price", 20.0}, {"currency", "USD"}, {"billingPeriod", "monthly"},
        {"hasPrice", true}, {"renewsAt", renewsAt}, {"status", "active"}, {"source", "manual"}
    };
    QVariantMap limit{
        {"id", "l1"}, {"name", "Weekly limit"}, {"percent", 10.0}, {"remaining", 90.0},
        {"used", 10.0}, {"hasPercent", true}, {"hasUsed", true}, {"hasRemaining", true},
        {"unit", "percent"}, {"confidence", "live"}, {"resetsAt", resetsAt}
    };
    QVariantMap provider{
        {"id", "p1"}, {"type", "openai"}, {"name", "Test Keys"}, {"enabled", true},
        {"configured", true}, {"connection", "online"}, {"authStatus", "authorized"},
        {"limits", QVariantList{limit}}, {"subscription", subscription}
    };
    FakeUiController controller;
    QQmlEngine engine;
    QString qmlError;
    QScopedPointer<QObject> view(createViewFromQml(engine, controller, QStringLiteral("ProviderRow.qml"),
                                                  QVariantMap{{"theme", testThemeMap()},
                                                              {"strings", strings},
                                                              {"provider", provider},
                                                              {"settings", settingsFixture()}},
                                                  &qmlError));
    QVERIFY2(view, qPrintable(qmlError));
    view->setProperty("width", 420);
    view->setProperty("height", 300);
    auto *summary = view->findChild<QObject *>(QStringLiteral("subscriptionSummaryLabel"));
    QVERIFY(summary);
    const QString before = summary->property("text").toString();
    QVERIFY2(before.contains(QStringLiteral("Renews")) && before.contains(QStringLiteral("s)")), qPrintable(before));
    QTest::qWait(1200);
    // Without a tick the QML binding is not refreshed.
    QCOMPARE(summary->property("text").toString(), before);
    view->setProperty("countdownTick", 1);
    const QString after = summary->property("text").toString();
    QVERIFY2(after != before, qPrintable(before + " -> " + after));
    QVERIFY(after.contains(QStringLiteral("Renews")));
}

void TestLoginFlow::providerDetailCountdownFollowsTick()
{
    const QVariantMap strings = readJsonMap(QStringLiteral(AIUM_SOURCE_DIR "/i18n/en.json"));
    const QString renewsAt = QDateTime::currentDateTimeUtc().addSecs(40).toString(Qt::ISODate);
    const QString resetsAt = QDateTime::currentDateTimeUtc().addSecs(45).toString(Qt::ISODate);
    QVariantMap subscription{
        {"name", "Pro"}, {"price", 20.0}, {"currency", "USD"}, {"billingPeriod", "monthly"},
        {"hasPrice", true}, {"renewsAt", renewsAt}, {"status", "active"}, {"source", "manual"}
    };
    QVariantMap limit{
        {"id", "l1"}, {"name", "Weekly limit"}, {"percent", 10.0}, {"remaining", 90.0},
        {"used", 10.0}, {"hasPercent", true}, {"hasUsed", true}, {"hasRemaining", true},
        {"unit", "percent"}, {"confidence", "live"}, {"resetsAt", resetsAt}
    };
    QVariantMap provider{
        {"id", "p1"}, {"type", "openai"}, {"name", "Test Keys"}, {"enabled", true},
        {"configured", true}, {"connection", "online"}, {"authStatus", "authorized"},
        {"limits", QVariantList{limit}}, {"subscription", subscription}
    };
    FakeUiController controller;
    QQmlEngine engine;
    QString qmlError;
    QScopedPointer<QObject> view(createViewFromQml(engine, controller, QStringLiteral("ProviderDetail.qml"),
                                                  QVariantMap{{"theme", testThemeMap()},
                                                              {"strings", strings},
                                                              {"provider", provider},
                                                              {"settings", settingsFixture()}},
                                                  &qmlError));
    QVERIFY2(view, qPrintable(qmlError));
    auto *renewsLabel = view->findChild<QObject *>(QStringLiteral("subscriptionRenewsLabel"));
    QVERIFY(renewsLabel);
    const QString before = renewsLabel->property("text").toString();
    QVERIFY2(before.contains(QStringLiteral("Pro")) || before.contains(QStringLiteral("Renews")), qPrintable(before));
    QTest::qWait(1200);
    QCOMPARE(renewsLabel->property("text").toString(), before);
    view->setProperty("countdownTick", 1);
    const QString after = renewsLabel->property("text").toString();
    QVERIFY2(after != before, qPrintable(before + " -> " + after));
    QVERIFY(after.contains(QStringLiteral("Renews")));
}

static QList<QObject *> findAllByName(QObject *root, const QString &name)
{
    QList<QObject *> out;
    QSet<QObject *> seen;
    std::function<void(QObject *)> visit = [&](QObject *o) {
        if (!o || seen.contains(o)) return;
        seen.insert(o);
        if (o->objectName() == name) out.append(o);
        for (QObject *c : o->children()) visit(c);
        if (auto *item = qobject_cast<QQuickItem *>(o))
            for (QQuickItem *c : item->childItems()) visit(c);
    };
    visit(root);
    return out;
}
static QObject *findOneByName(QObject *root, const QString &name)
{
    const QList<QObject *> all = findAllByName(root, name);
    return all.isEmpty() ? nullptr : all.first();
}

void TestLoginFlow::historyRefreshEmptyStateCurrenciesAndChartScale()
{
    const QVariantMap strings = readJsonMap(QStringLiteral(AIUM_SOURCE_DIR "/i18n/en.json"));
    QVERIFY(!strings.isEmpty());
    FakeUiController controller;
    QQmlEngine engine;
    QString qmlError;
    QVariantMap initial{
        {"theme", testThemeMap()}, {"strings", strings},
        {"settings", settingsFixture()}, {"days", 30}
    };
    QScopedPointer<QObject> view(createViewFromQml(engine, controller, QStringLiteral("HistoryView.qml"),
                                                  initial, &qmlError));
    QVERIFY2(view, qPrintable(qmlError));
    view->setProperty("width", 420);
    view->setProperty("height", 800);

    // Initial load requests 30 days and waits with a loading spinner, not the empty state.
    QTRY_COMPARE_WITH_TIMEOUT(controller.historyCalls, 1, 2000);
    QCOMPARE(controller.lastHistoryDays, 30);
    QVERIFY(view->property("loading").toBool());
    QVERIFY(!view->property("hasLoaded").toBool());
    auto *emptyState = findOneByName(view.data(), QStringLiteral("historyEmptyState"));
    QVERIFY(emptyState);
    QVERIFY(!emptyState->property("visible").toBool());

    // Empty history shows a localized hint instead of zero tiles and blank space.
    emit controller.historyReady(30, QStringLiteral("{\"daily\":[],\"providers\":[],\"models\":[],\"limits\":[],\"forecast\":[]}"),
                                 QString());
    QTRY_VERIFY_WITH_TIMEOUT(!view->property("loading").toBool(), 2000);
    QVERIFY(view->property("hasLoaded").toBool());
    QVERIFY(emptyState->property("visible").toBool());
    auto *emptyTitle = findOneByName(view.data(), QStringLiteral("historyEmptyTitle"));
    auto *emptyHint = findOneByName(view.data(), QStringLiteral("historyEmptyHint"));
    QVERIFY(emptyTitle && emptyHint);
    QCOMPARE(emptyTitle->property("text").toString(), strings.value(QStringLiteral("historyEmptyTitle")).toString());
    QCOMPARE(emptyHint->property("text").toString(), strings.value(QStringLiteral("historyEmptyHint")).toString());
    QVariant hasData;
    QVERIFY(QMetaObject::invokeMethod(view.data(), "hasHistoryData", Q_RETURN_ARG(QVariant, hasData)));
    QVERIFY(!hasData.toBool());

    // 90-day fixture: a day with a huge cost but few tokens must not shrink the token bars.
    QJsonArray daily;
    QJsonArray providers;
    QJsonArray models;
    for (int i = 0; i < 90; ++i) {
        QJsonObject day{
            {"date", QDate(2026, 10, 1).addDays(i).toString(Qt::ISODate)},
            {"inputTokens", i == 1 ? 2000 : (i == 0 ? 100 : 10)},
            {"outputTokens", 0},
            {"requests", 1},
            {"cost", i == 0 ? 500.0 : (i == 1 ? 1.0 : (i == 2 ? 30.0 : 0.5))},
            {"currency", i == 2 ? QStringLiteral("EUR") : QStringLiteral("USD")}
        };
        daily.append(day);
    }
    providers.append(QJsonObject{
        {"provider", QStringLiteral("Extremely long provider display name that must elide and never widen the window")},
        {"inputTokens", 2000}, {"outputTokens", 0}, {"cost", 30.0}, {"currency", QStringLiteral("EUR")}
    });
    models.append(QJsonObject{
        {"model", QStringLiteral("vendor/extremely-long-model-name-with-many-segments-that-must-elide-2027")},
        {"inputTokens", 2000}, {"outputTokens", 0}, {"cost", 501.0}, {"currency", QStringLiteral("USD")}
    });
    const QJsonObject stats{
        {"daily", daily}, {"providers", providers}, {"models", models},
        {"limits", QJsonArray{}}, {"forecast", QJsonArray{}}
    };
    const QString json90 = QString::fromUtf8(QJsonDocument(stats).toJson(QJsonDocument::Compact));

    view->setProperty("days", 90);
    QTRY_COMPARE_WITH_TIMEOUT(controller.historyCalls, 2, 2000);
    QCOMPARE(controller.lastHistoryDays, 90);
    emit controller.historyReady(90, json90, QString());
    QTRY_VERIFY_WITH_TIMEOUT(!view->property("loading").toBool(), 2000);
    QVERIFY(!emptyState->property("visible").toBool());

    // Chart scale uses tokens only: max is 2000 even though day 0 has cost 500 USD.
    QVariant maxRet;
    QVERIFY(QMetaObject::invokeMethod(view.data(), "maxDaily", Q_RETURN_ARG(QVariant, maxRet)));
    QCOMPARE(maxRet.toDouble(), 2000.0);
    auto *maxLabel = findOneByName(view.data(), QStringLiteral("chartMaxLabel"));
    QVERIFY(maxLabel);
    QCOMPARE(maxLabel->property("text").toString(), QStringLiteral("max 2.0K"));
    QVERIFY(view->property("wideChart").toBool());
    QCOMPARE(view->property("chartSlot").toReal(), 16.0);
    QTRY_COMPARE_WITH_TIMEOUT(findAllByName(view.data(), QStringLiteral("chartBar")).size(), 90, 2000);
    double fullBarHeight = 0.0;
    double smallBarHeight = 0.0;
    for (QObject *item : findAllByName(view.data(), QStringLiteral("chartBarItem"))) {
        const double tokens = item->property("tokens").toDouble();
        auto *bar = findOneByName(item, QStringLiteral("chartBar"));
        QVERIFY(bar);
        if (tokens == 2000.0) fullBarHeight = bar->property("height").toDouble();
        if (tokens == 100.0) smallBarHeight = bar->property("height").toDouble();
    }
    QVERIFY2(qAbs(fullBarHeight - 66.0) < 0.5, qPrintable(QString::number(fullBarHeight)));
    QVERIFY2(qAbs(smallBarHeight - 3.3) < 0.5, qPrintable(QString::number(smallBarHeight)));

    // 90 daily labels stay readable: every 5th day is labelled and bars scroll horizontally.
    int visibleLabels = 0;
    for (QObject *lbl : findAllByName(view.data(), QStringLiteral("chartDayLabel")))
        if (lbl->property("visible").toBool()) ++visibleLabels;
    QCOMPARE(visibleLabels, 18);
    auto *firstBarItem = findOneByName(view.data(), QStringLiteral("chartBarItem"));
    QVERIFY(firstBarItem);
    auto *firstBarQItem = qobject_cast<QQuickItem *>(firstBarItem);
    QVERIFY(firstBarQItem);
    QQuickItem *plot = firstBarQItem->parentItem();
    QVERIFY(plot);
    QVERIFY(plot->width() >= 90 * 16.0);

    // Costs stay per currency (never summed across currencies) and carry the currency label.
    auto *costTotal = findOneByName(view.data(), QStringLiteral("historyTotalCost"));
    QVERIFY(costTotal);
    const QString costText = costTotal->property("text").toString();
    QVERIFY2(costText.contains(QStringLiteral("$544.50")), qPrintable(costText));
    QVERIFY2(costText.contains(QStringLiteral("30.00 EUR")), qPrintable(costText));
    QVERIFY2(!costText.contains(QStringLiteral("574.50")), qPrintable(costText));
    QVERIFY(costText.contains(QLatin1Char('\n')));
    QCOMPARE(view->property("costCurrencyCount").toInt(), 2);

    // Long provider/model names elide instead of stretching the rows; costs show their own currency.
    auto *providerName = findOneByName(view.data(), QStringLiteral("providerRowName"));
    auto *modelName = findOneByName(view.data(), QStringLiteral("modelRowName"));
    auto *providerCost = findOneByName(view.data(), QStringLiteral("providerRowCost"));
    QVERIFY(providerName && modelName && providerCost);
    QVERIFY(providerName->property("elide").toInt() != 0); // elided, never overflowing
    QVERIFY(modelName->property("elide").toInt() != 0);
    QCOMPARE(providerCost->property("text").toString(), QStringLiteral("30.00 EUR"));

    // A new snapshot while the history tab is visible reloads the data.
    const int before = controller.historyCalls;
    emit controller.snapshotChanged();
    QTRY_COMPARE_WITH_TIMEOUT(controller.historyCalls, before + 1, 2000);
    emit controller.historyReady(90, json90, QString());
    QTRY_VERIFY_WITH_TIMEOUT(!view->property("loading").toBool(), 2000);

    // Window reactivation (reloadKey) also refreshes a visible history tab.
    view->setProperty("reloadKey", 1);
    QTRY_COMPARE_WITH_TIMEOUT(controller.historyCalls, before + 2, 2000);
    emit controller.historyReady(90, json90, QString());
    QTRY_VERIFY_WITH_TIMEOUT(!view->property("loading").toBool(), 2000);

    // Hidden history tab ignores snapshot changes until it becomes visible again.
    view->setProperty("active", false);
    emit controller.snapshotChanged();
    QTest::qWait(80);
    QCOMPARE(controller.historyCalls, before + 2);
    view->setProperty("reloadKey", 2);
    QTest::qWait(80);
    QCOMPARE(controller.historyCalls, before + 2); // inactive tab ignores reload keys too
    view->setProperty("active", true);
    QTRY_COMPARE_WITH_TIMEOUT(controller.historyCalls, before + 3, 2000);

    // Errors surface without showing the empty state and clear stale data.
    emit controller.historyReady(90, QString(), QStringLiteral("daemon timeout"));
    QTRY_VERIFY_WITH_TIMEOUT(!view->property("loading").toBool(), 2000);
    QVERIFY(view->property("errorText").toString().contains(QStringLiteral("daemon timeout")));
    QVariant emptyRet;
    QVERIFY(QMetaObject::invokeMethod(view.data(), "showEmptyState", Q_RETURN_ARG(QVariant, emptyRet)));
    QVERIFY(!emptyRet.toBool());
    QVERIFY(!emptyState->property("visible").toBool());
}

static QVariantMap subscriptionTestSettings()
{
    const QString json = QStringLiteral(
        "{\"language\":\"en\",\"theme\":\"dark\",\"refreshSeconds\":300,"
        "\"historyRetentionDays\":90,\"warnThreshold\":60,\"highThreshold\":80,"
        "\"criticalThreshold\":95,\"notificationsEnabled\":true,\"exchangeRates\":{},"
        "\"onboardingComplete\":true,\"providers\":["
        "{\"id\":\"p1\",\"type\":\"openai\",\"name\":\"OpenAI Keys\",\"enabled\":true,"
        "\"refreshSeconds\":0,\"monthlyBudget\":0,\"budgetCurrency\":\"USD\",\"lowBalanceThreshold\":0,"
        "\"notifications\":{},\"manualSubscription\":{},\"options\":{}},"
        "{\"id\":\"p2\",\"type\":\"anthropic\",\"name\":\"Claude\",\"enabled\":true,"
        "\"refreshSeconds\":0,\"monthlyBudget\":0,\"budgetCurrency\":\"USD\",\"lowBalanceThreshold\":0,"
        "\"notifications\":{},\"manualSubscription\":{\"name\":\"Second Pro\",\"price\":20,"
        "\"currency\":\"EUR\",\"billingPeriod\":\"monthly\",\"renewsAt\":\"2026-05-01T12:00:00Z\","
        "\"expiresAt\":\"2026-06-01T12:00:00Z\",\"status\":\"active\",\"enabled\":true},\"options\":{}},"
        "{\"id\":\"p3\",\"type\":\"deepseek\",\"name\":\"DeepSeek\",\"enabled\":true,"
        "\"refreshSeconds\":0,\"monthlyBudget\":0,\"budgetCurrency\":\"USD\",\"lowBalanceThreshold\":0,"
        "\"notifications\":{},\"manualSubscription\":{},\"options\":{}}]}");
    return QJsonDocument::fromJson(json.toUtf8()).toVariant().toMap();
}

void TestLoginFlow::subscriptionsEditorValidationAndProviderSync()
{
    const QVariantMap strings = readJsonMap(QStringLiteral(AIUM_SOURCE_DIR "/i18n/en.json"));
    QVERIFY(!strings.isEmpty());
    FakeUiController controller;
    QQmlEngine engine;
    const QVariantMap settings = subscriptionTestSettings();
    const QVariantList providers{
        QVariantMap{{"id", "p1"}, {"name", "OpenAI Keys"}},
        QVariantMap{{"id", "p2"}, {"name", "Claude"}},
        QVariantMap{{"id", "p3"}, {"name", "DeepSeek"}}
    };
    QVariantMap initial{
        {"theme", testThemeMap()}, {"strings", strings}, {"settings", settings},
        {"providers", providers},
        {"subscriptions", QVariantMap{{"entries", QVariantList{}}, {"totalsByCurrency", QVariantList{}}}}
    };
    QString qmlError;
    QScopedPointer<QObject> view(createViewFromQml(engine, controller, QStringLiteral("SubscriptionsView.qml"),
                                                  initial, &qmlError));
    QVERIFY2(view, qPrintable(qmlError));
    view->setProperty("width", 420);
    view->setProperty("height", 800);

    // The selector tracks the edited provider and loads the first one initially.
    QCOMPARE(view->property("editProviderId").toString(), QStringLiteral("p1"));
    auto *combo = findOneByName(view.data(), QStringLiteral("providerCombo"));
    QVERIFY(combo);
    QTRY_COMPARE_WITH_TIMEOUT(combo->property("currentIndex").toInt(), 0, 2000);

    // Loading a provider right after creation (before the Loader item is ready) still
    // populates the form fields once the editor is instantiated.
    QVERIFY(QMetaObject::invokeMethod(view.data(), "loadForm", Q_ARG(QVariant, QStringLiteral("p2"))));
    auto *renewsFieldEarly = findOneByName(view.data(), QStringLiteral("subRenewsField"));
    QTRY_VERIFY_WITH_TIMEOUT(renewsFieldEarly != nullptr, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(renewsFieldEarly->property("text").toString(), QStringLiteral("2026-05-01"), 2000);
    QVERIFY(QMetaObject::invokeMethod(view.data(), "loadForm", Q_ARG(QVariant, QStringLiteral("p1"))));

    QSignalSpy updates(view.data(), SIGNAL(updateProvider(QString, QVariant)));
    QVERIFY(updates.isValid());

    auto setForm = [&](const QVariantMap &form) { view->setProperty("editForm", form); };
    auto formWith = [&](const QString &name, const QString &price, const QString &currency,
                        const QString &renews, const QString &expires) {
        return QVariantMap{{"name", name}, {"price", price}, {"currency", currency},
                           {"billingPeriod", "monthly"}, {"renewsAt", renews}, {"expiresAt", expires},
                           {"status", "active"}, {"enabled", true}};
    };

    // Invalid calendar date: rejected with a field-level error, nothing saved.
    setForm(formWith("Pro", "19.99", "EUR", "2027-02-30", ""));
    QVERIFY(QMetaObject::invokeMethod(view.data(), "saveForm"));
    QCOMPARE(updates.count(), 0);
    auto *errRenews = findOneByName(view.data(), QStringLiteral("subErrRenews"));
    QVERIFY(errRenews);
    QTRY_VERIFY_WITH_TIMEOUT(errRenews->property("visible").toBool(), 2000);
    QVERIFY2(errRenews->property("text").toString().contains(QStringLiteral("valid date")),
             qPrintable(errRenews->property("text").toString()));
    QVERIFY(!findOneByName(view.data(), QStringLiteral("subErrPrice"))->property("visible").toBool());

    // Invalid price: rejected at the price field.
    setForm(formWith("Pro", "-3", "EUR", "2027-01-15", ""));
    QVERIFY(QMetaObject::invokeMethod(view.data(), "saveForm"));
    QCOMPARE(updates.count(), 0);
    auto *errPrice = findOneByName(view.data(), QStringLiteral("subErrPrice"));
    QTRY_VERIFY_WITH_TIMEOUT(errPrice->property("visible").toBool(), 2000);
    QVERIFY2(errPrice->property("text").toString().contains(QStringLiteral("non-negative")),
             qPrintable(errPrice->property("text").toString()));

    // Missing name with other manual data: rejected with the name error.
    setForm(formWith("", "", "USD", "2027-01-15", ""));
    QVERIFY(QMetaObject::invokeMethod(view.data(), "saveForm"));
    QCOMPARE(updates.count(), 0);
    auto *errName = findOneByName(view.data(), QStringLiteral("subErrName"));
    QTRY_VERIFY_WITH_TIMEOUT(errName->property("visible").toBool(), 2000);
    QVERIFY2(errName->property("text").toString().contains(QStringLiteral("name is required")),
             qPrintable(errName->property("text").toString()));

    // Expiry before renewal is rejected at the expiry field.
    setForm(formWith("Pro", "10", "USD", "2027-02-01", "2027-01-15"));
    QVERIFY(QMetaObject::invokeMethod(view.data(), "saveForm"));
    QCOMPARE(updates.count(), 0);
    auto *errExpires = findOneByName(view.data(), QStringLiteral("subErrExpires"));
    QTRY_VERIFY_WITH_TIMEOUT(errExpires->property("visible").toBool(), 2000);
    QVERIFY(errExpires->property("text").toString().contains(QStringLiteral("earlier")));

    // Valid form is saved as noon UTC calendar dates (no timezone shift) and confirmed.
    setForm(formWith("Pro", "19,99", "eur", "2027-01-15", "2027-02-01"));
    QVERIFY(QMetaObject::invokeMethod(view.data(), "saveForm"));
    QCOMPARE(updates.count(), 1);
    auto *status = findOneByName(view.data(), QStringLiteral("subSaveStatus"));
    QVERIFY(status);
    QTRY_VERIFY_WITH_TIMEOUT(status->property("visible").toBool(), 2000);
    QCOMPARE(status->property("text").toString(), strings.value(QStringLiteral("manualSubscriptionSaved")).toString());
    QVERIFY(!findOneByName(view.data(), QStringLiteral("subErrRenews"))->property("visible").toBool());
    const QList<QVariant> args = updates.takeFirst();
    QCOMPARE(args.at(0).toString(), QStringLiteral("p1"));
    const QVariantMap patch = args.at(1).toMap();
    const QVariantMap ms = patch.value(QStringLiteral("manualSubscription")).toMap();
    QCOMPARE(ms.value(QStringLiteral("renewsAt")).toString(), QStringLiteral("2027-01-15T12:00:00Z"));
    QCOMPARE(ms.value(QStringLiteral("expiresAt")).toString(), QStringLiteral("2027-02-01T12:00:00Z"));
    QCOMPARE(ms.value(QStringLiteral("price")).toDouble(), 19.99);
    QCOMPARE(ms.value(QStringLiteral("currency")).toString(), QStringLiteral("EUR"));
    QCOMPARE(ms.value(QStringLiteral("name")).toString(), QStringLiteral("Pro"));

    // Saving and reloading the stored settings shows the same calendar dates.
    QVariantMap updatedSettings = subscriptionTestSettings();
    QVariantList savedProviders = updatedSettings.value(QStringLiteral("providers")).toList();
    QVariantMap p1 = savedProviders.at(0).toMap();
    p1.insert(QStringLiteral("manualSubscription"), ms);
    savedProviders[0] = p1;
    updatedSettings.insert(QStringLiteral("providers"), savedProviders);
    view->setProperty("settings", updatedSettings);
    QVERIFY(QMetaObject::invokeMethod(view.data(), "loadForm", Q_ARG(QVariant, QStringLiteral("p1"))));
    const QVariantMap reloadedForm = view->property("editForm").toMap();
    QCOMPARE(reloadedForm.value(QStringLiteral("renewsAt")).toString(), QStringLiteral("2027-01-15"));
    QCOMPARE(reloadedForm.value(QStringLiteral("expiresAt")).toString(), QStringLiteral("2027-02-01"));
    QCOMPARE(reloadedForm.value(QStringLiteral("price")).toString(), QStringLiteral("19.99"));
    auto *renewsField = findOneByName(view.data(), QStringLiteral("subRenewsField"));
    QVERIFY(renewsField);
    QTRY_COMPARE_WITH_TIMEOUT(renewsField->property("text").toString(), QStringLiteral("2027-01-15"), 2000);
    QCOMPARE(findOneByName(view.data(), QStringLiteral("subExpiresField"))->property("text").toString(),
             QStringLiteral("2027-02-01"));

    // Selecting another provider loads its stored subscription and updates the combo.
    QVERIFY(QMetaObject::invokeMethod(view.data(), "loadForm", Q_ARG(QVariant, QStringLiteral("p2"))));
    QCOMPARE(view->property("editProviderId").toString(), QStringLiteral("p2"));
    QTRY_COMPARE_WITH_TIMEOUT(combo->property("currentIndex").toInt(), 1, 2000);
    const QVariantMap p2Form = view->property("editForm").toMap();
    QCOMPARE(p2Form.value(QStringLiteral("name")).toString(), QStringLiteral("Second Pro"));
    QCOMPARE(p2Form.value(QStringLiteral("renewsAt")).toString(), QStringLiteral("2026-05-01"));
    QTRY_COMPARE_WITH_TIMEOUT(renewsField->property("text").toString(), QStringLiteral("2026-05-01"), 2000);

    // When the provider list changes the selection stays in sync: a removed provider
    // falls back to the first available one and the combo index follows.
    view->setProperty("providers", QVariantList{
        QVariantMap{{"id", "p3"}, {"name", "DeepSeek"}},
        QVariantMap{{"id", "p2"}, {"name", "Claude"}}
    });
    QCOMPARE(view->property("editProviderId").toString(), QStringLiteral("p2"));
    QTRY_COMPARE_WITH_TIMEOUT(combo->property("currentIndex").toInt(), 1, 2000);

    view->setProperty("providers", QVariantList{
        QVariantMap{{"id", "p3"}, {"name", "DeepSeek"}}
    });
    QTRY_COMPARE_WITH_TIMEOUT(view->property("editProviderId").toString(), QStringLiteral("p3"), 2000);
    QTRY_COMPARE_WITH_TIMEOUT(combo->property("currentIndex").toInt(), 0, 2000);
    QCOMPARE(view->property("editForm").toMap().value(QStringLiteral("name")).toString(), QString());
}

void TestLoginFlow::settingsManualSubscriptionSharesDateLogic()
{
    const QVariantMap strings = readJsonMap(QStringLiteral(AIUM_SOURCE_DIR "/i18n/en.json"));
    QVERIFY(!strings.isEmpty());
    FakeUiController controller;
    QQmlEngine engine;
    QVariantMap initial{
        {"theme", testThemeMap()}, {"strings", strings},
        {"settings", subscriptionTestSettings()},
        {"providerTypes", QVariantMap{{"openai", QVariantMap{{"name", "OpenAI"}}}}},
        {"providersData", QVariantList{}}, {"setupInfo", QVariantMap{}}
    };
    QString qmlError;
    QScopedPointer<QObject> view(createViewFromQml(engine, controller, QStringLiteral("SettingsView.qml"),
                                                  initial, &qmlError));
    QVERIFY2(view, qPrintable(qmlError));
    QVERIFY(QObject::connect(view.data(), SIGNAL(saveSettings(QVariant)),
                             &controller, SLOT(handleSaveSettings(QVariant))));
    view->setProperty("advancedOpen", true);

    auto *nameField = view->findChild<QObject *>(QStringLiteral("msNameField"));
    auto *priceField = view->findChild<QObject *>(QStringLiteral("msPriceField"));
    auto *currencyField = view->findChild<QObject *>(QStringLiteral("msCurrencyField"));
    auto *renewsField = view->findChild<QObject *>(QStringLiteral("msRenewsField"));
    auto *expiresField = view->findChild<QObject *>(QStringLiteral("msExpiresField"));
    auto *enabledCheck = view->findChild<QObject *>(QStringLiteral("msEnabledCheck"));
    auto *statusLabel = view->findChild<QObject *>(QStringLiteral("secretStatusLabel"));
    auto *manualError = view->findChild<QObject *>(QStringLiteral("manualSubscriptionError"));
    auto *linkButton = view->findChild<QObject *>(QStringLiteral("openSubscriptionsButton"));
    QVERIFY2(nameField, "msNameField");
    QVERIFY2(priceField, "msPriceField");
    QVERIFY2(currencyField, "msCurrencyField");
    QVERIFY2(renewsField, "msRenewsField");
    QVERIFY2(expiresField, "msExpiresField");
    QVERIFY2(enabledCheck, "msEnabledCheck");
    QVERIFY2(statusLabel, "secretStatusLabel");
    QVERIFY2(manualError, "manualSubscriptionError");
    QVERIFY2(linkButton, "openSubscriptionsButton");

    // Shared validation rejects invalid price/date before any controller call.
    nameField->setProperty("text", "Pro");
    priceField->setProperty("text", "abc");
    currencyField->setProperty("text", "EUR");
    renewsField->setProperty("text", "2027-01-15");
    expiresField->setProperty("text", "2027-02-01");
    enabledCheck->setProperty("checked", true);
    QVERIFY(QMetaObject::invokeMethod(view.data(), "doSaveAndTest"));
    QCOMPARE(controller.saveCalls, 0);
    QVERIFY(manualError->property("visible").toBool());
    QVERIFY2(manualError->property("text").toString().contains(QStringLiteral("non-negative")),
             qPrintable(manualError->property("text").toString()));

    priceField->setProperty("text", "19,99");
    renewsField->setProperty("text", "2027-02-30");
    QVERIFY(QMetaObject::invokeMethod(view.data(), "doSaveAndTest"));
    QCOMPARE(controller.saveCalls, 0);
    QVERIFY2(statusLabel->property("text").toString().contains(QStringLiteral("valid date")),
             qPrintable(statusLabel->property("text").toString()));

    // Valid values save noon UTC calendar dates shared with SubscriptionsView.
    renewsField->setProperty("text", "2027-01-15");
    QVERIFY(QMetaObject::invokeMethod(view.data(), "doSaveAndTest"));
    QCOMPARE(controller.saveCalls, 1);
    const QJsonObject saved = QJsonDocument::fromJson(controller.lastSettingsJson.toUtf8()).object();
    const QJsonObject ms = saved.value("providers").toArray().at(0).toObject()
                               .value("manualSubscription").toObject();
    QCOMPARE(ms.value("renewsAt").toString(), QStringLiteral("2027-01-15T12:00:00Z"));
    QCOMPARE(ms.value("expiresAt").toString(), QStringLiteral("2027-02-01T12:00:00Z"));
    QCOMPARE(ms.value("price").toDouble(), 19.99);
    QCOMPARE(ms.value("currency").toString(), QStringLiteral("EUR"));
    emit controller.settingsSaveFinished(true, QStringLiteral("OK"));

    // Reloading the saved settings populates the same dates back into the fields.
    view->setProperty("settings", saved.toVariantMap());
    QTRY_COMPARE_WITH_TIMEOUT(renewsField->property("text").toString(), QStringLiteral("2027-01-15"), 2000);
    QCOMPARE(expiresField->property("text").toString(), QStringLiteral("2027-02-01"));

    // The shared-logic hint and link to the canonical Subscriptions tab are present.
    QSignalSpy linkSpy(view.data(), SIGNAL(openSubscriptionsRequested()));
    QVERIFY(linkSpy.isValid());
    QVERIFY(linkButton->property("text").toString().contains(QStringLiteral("Subscriptions")));
    QVERIFY(QMetaObject::invokeMethod(linkButton, "clicked"));
    QCOMPARE(linkSpy.count(), 1);
}

void TestLoginFlow::trayMenuAndTooltipFollowLanguage()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    EnvVar xdg("XDG_DATA_HOME");
    EnvVar configEnv("AIUM_CONFIG");
    EnvVar dataEnv("AIUM_DATA_DIR");
    EnvVar cacheEnv("AIUM_CACHE_DIR");
    EnvVar secretsEnv("AIUM_ALLOW_MEMORY_SECRETS");
    EnvVar busEnv("DBUS_SESSION_BUS_ADDRESS");
    EnvVar forceLocalEnv("AIUM_FORCE_LOCAL");
    xdg.set(tmp.filePath("xdg").toUtf8());
    forceLocalEnv.set("1");
    busEnv.set(QByteArrayLiteral("unix:path=") + QFile::encodeName(tmp.filePath("no-session-bus")));
    QDBusConnection::disconnectFromBus(QStringLiteral("session"));
    isolateAppDirs(tmp);

    const QJsonObject cfg{
        {"language", "pl"},
        {"theme", "dark"},
        {"refreshSeconds", 3600},
        {"historyRetentionDays", 30},
        {"notificationsEnabled", false},
        {"onboardingComplete", true},
        {"providers", QJsonArray{QJsonObject{
            {"id", "disabled-provider"}, {"type", "openai"}, {"name", "Disabled"},
            {"enabled", false}, {"secretKey", "disabled-key"},
        }}},
    };
    writeFile(tmp.filePath("config.json"), QJsonDocument(cfg).toJson(QJsonDocument::Compact));

    AppController controller;
    QTRY_VERIFY_WITH_TIMEOUT(
        QJsonDocument::fromJson(controller.snapshotJson().toUtf8()).object()
                .value("settings").toObject().value("language").toString() == QLatin1String("pl"),
        3000);

    // language="pl": tray menu and fallback tooltip are Polish.
    const QStringList polishLabels{QStringLiteral("Otwórz Monitor AI Usage"), QStringLiteral("Odśwież wszystkie"),
                                   QStringLiteral("Zakończ")};
    QCOMPARE(controller.trayMenuLabels(), polishLabels);
    QCOMPARE(controller.trayToolTipText(), QStringLiteral("Monitor AI Usage"));
    QVERIFY(controller.stringsJson().contains(QStringLiteral("Otwórz Monitor AI Usage")));

    // Switching the language updates the already-created tray menu without a restart.
    QJsonObject settings = QJsonDocument::fromJson(controller.snapshotJson().toUtf8()).object()
                               .value("settings").toObject();
    settings.insert("language", "en");
    QSignalSpy saveSpy(&controller, &AppController::settingsSaveFinished);
    controller.saveSettings(QString::fromUtf8(QJsonDocument(settings).toJson(QJsonDocument::Compact)));
    QTRY_COMPARE_WITH_TIMEOUT(saveSpy.count(), 1, 2000);
    QVERIFY(saveSpy.takeFirst().at(0).toBool());
    const QStringList englishLabels{QStringLiteral("Open AI Usage Monitor"), QStringLiteral("Refresh all"),
                                    QStringLiteral("Quit")};
    QTRY_COMPARE_WITH_TIMEOUT(controller.trayMenuLabels(), englishLabels, 3000);
    QTRY_COMPARE_WITH_TIMEOUT(controller.trayToolTipText(), QStringLiteral("AI Usage Monitor"), 3000);
    QVERIFY(controller.stringsJson().contains(QStringLiteral("\"trayOpen\": \"Open AI Usage Monitor\"")));
}

void TestLoginFlow::usageEmptyStateAndProviderFiltering()
{
    const QVariantMap strings = readJsonMap(QStringLiteral(AIUM_SOURCE_DIR "/i18n/en.json"));
    QVERIFY(!strings.isEmpty());
    FakeUiController controller;
    QQmlEngine engine;
    QVariantMap initial{
        {"theme", testThemeMap()}, {"strings", strings}, {"providers", QVariantList{}},
        {"settings", settingsFixture()}, {"showRemaining", false}, {"countdownTick", 0}
    };
    QString qmlError;
    QScopedPointer<QObject> view(createViewFromQml(engine, controller, QStringLiteral("UsageView.qml"),
                                                  initial, &qmlError));
    QVERIFY2(view, qPrintable(qmlError));
    view->setProperty("width", 800);
    view->setProperty("height", 600);

    // No providers at all: the localized empty state is shown and no stale rows exist.
    auto *emptyState = findOneByName(view.data(), QStringLiteral("usageEmptyState"));
    auto *emptyTitle = findOneByName(view.data(), QStringLiteral("usageEmptyTitle"));
    auto *emptyText = findOneByName(view.data(), QStringLiteral("usageEmptyText"));
    auto *list = findOneByName(view.data(), QStringLiteral("usageProviderList"));
    auto *showingLabel = findOneByName(view.data(), QStringLiteral("usageShowingLabel"));
    QVERIFY(emptyState && emptyTitle && emptyText && list && showingLabel);
    QCOMPARE(list->property("count").toInt(), 0);
    QVERIFY(emptyState->property("visible").toBool());
    QCOMPARE(emptyTitle->property("text").toString(),
             strings.value(QStringLiteral("noConfiguredProvidersTitle")).toString());
    QCOMPARE(emptyText->property("text").toString(),
             strings.value(QStringLiteral("noConfiguredProvidersText")).toString());
    QVERIFY(!showingLabel->property("visible").toBool());

    // Unconfigured providers never render a row or take space in the list.
    const QVariantMap unconfigured{
        {"id", "p-off"}, {"type", "openai"}, {"name", "Unconfigured"},
        {"enabled", true}, {"configured", false}, {"limits", QVariantList{}}
    };
    view->setProperty("providers", QVariantList{unconfigured});
    QTRY_COMPARE_WITH_TIMEOUT(list->property("count").toInt(), 0, 1000);
    QVERIFY(emptyState->property("visible").toBool());

    // One configured provider + one unconfigured: only the configured row is shown and
    // the used/remaining caption follows showRemaining.
    const QVariantMap limit{
        {"id", "l1"}, {"name", "Weekly limit"}, {"percent", 10.0}, {"remaining", 90.0},
        {"used", 10.0}, {"hasPercent", true}, {"hasUsed", true}, {"hasRemaining", true},
        {"unit", "percent"}, {"confidence", "live"},
        {"resetsAt", QDateTime::currentDateTimeUtc().addSecs(3600).toString(Qt::ISODate)}
    };
    const QVariantMap configured{
        {"id", "p1"}, {"type", "openai"}, {"name", "Enabled"}, {"enabled", true},
        {"configured", true}, {"connection", "online"}, {"authStatus", "authorized"},
        {"limits", QVariantList{limit}}
    };
    view->setProperty("providers", QVariantList{configured, unconfigured});
    QTRY_COMPARE_WITH_TIMEOUT(list->property("count").toInt(), 1, 1000);
    QVERIFY(!emptyState->property("visible").toBool());
    QVERIFY(showingLabel->property("visible").toBool());
    QCOMPARE(showingLabel->property("text").toString(),
             strings.value(QStringLiteral("showingUsed")).toString());
    view->setProperty("showRemaining", true);
    QTRY_COMPARE_WITH_TIMEOUT(showingLabel->property("text").toString(),
                              strings.value(QStringLiteral("showingRemaining")).toString(), 1000);

    // Removing all configured providers brings the empty state back.
    view->setProperty("providers", QVariantList{});
    QTRY_COMPARE_WITH_TIMEOUT(list->property("count").toInt(), 0, 1000);
    QVERIFY(emptyState->property("visible").toBool());
}

QTEST_MAIN(TestLoginFlow)
#include "test_loginflow.moc"