#include "providers/providers.h"
#include "providers/helpers.h"
#include "core/detection.h"
#include "core/secretstore.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTcpServer>
#include <QTcpSocket>
#include <QHostAddress>
#include <QEventLoop>
#include <QTimer>
#include <QTemporaryDir>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QUrl>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QtTest>
#include <sys/stat.h>

using namespace aium;

static QJsonDocument jd(const char *s) { return QJsonDocument::fromJson(QByteArray(s)); }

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

ProviderSnapshot runFetch(Provider &p, int timeoutMs = 6000)
{
    ProviderSnapshot out;
    bool called = false;
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    p.fetch([&](const ProviderSnapshot &s) {
        out = s;
        called = true;
        loop.quit();
    });
    timer.start(timeoutMs);
    loop.exec();
    if (!called)
        out.connection = QStringLiteral("timeout");
    return out;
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

class TestProviders : public QObject {
    Q_OBJECT
private slots:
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
        QCOMPARE(s.costMonth, 0.015);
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

    void openAiCosts()
    {
        ProviderSnapshot s;
        QString err;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const QJsonDocument doc = jd(QString(R"({"object":"page","data":[
            {"start_time":%1,"results":[{"amount":{"value":0.12,"currency":"usd"}}]},
            {"start_time":%2,"results":[{"amount":{"value":1.50,"currency":"usd"}}]}]})")
                                        .arg(now).arg(now - 10 * 86400).toUtf8().constData());
        QVERIFY(OpenAIProvider::parseCosts(doc, s, err));
        QVERIFY(s.hasCosts);
        QCOMPARE(s.costToday, 0.12);
        QCOMPARE(s.costWeek, 0.12);
        QCOMPARE(s.costMonth, 1.62);
        QCOMPARE(s.daily.size(), 2);
    }

    void anthropicCosts()
    {
        ProviderSnapshot s;
        QString err;
        const QDate today = QDate::currentDate();
        const QString start = QDateTime(today, QTime(0, 0), Qt::UTC).toString(Qt::ISODate);
        const QJsonDocument doc = jd(QString(R"({"data":[
            {"starting_at":"%1","results":[{"amount":"0.40","currency":"USD"},{"amount":0.10,"currency":"USD"}]}]})")
                                        .arg(start).toUtf8().constData());
        QVERIFY(AnthropicProvider::parseCosts(doc, s, err));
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

    void codexRefreshesExpiredTokenAndUpdatesAuthFile()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString authPath = tmp.path() + "/.codex/auth.json";
        const QString expiredJwt = jwtWithExp(QDateTime::currentSecsSinceEpoch() - 3600);
        const QJsonObject auth{
            {"auth_mode", "chatgpt"},
            {"unknown_field", "keep-me"},
            {"tokens", QJsonObject{
                {"access_token", expiredJwt},
                {"refresh_token", "old-refresh"},
                {"id_token", "old-id"},
                {"account_id", "acct-1"},
                {"extra_token_field", "keep-token-field"},
            }},
            {"last_refresh", "2020-01-01T00:00:00Z"},
        };
        const QByteArray original = QJsonDocument(auth).toJson(QJsonDocument::Indented);
        QVERIFY(writeFile(authPath, original));

        MockHttp mock;
        QVERIFY(mock.start());
        QList<QMap<QString, QString>> refreshForms;
        QStringList usageAuths;
        QString usageAccountHeader;
        mock.handler = [&](const MockHttp::Request &r) {
            if (r.method == "POST" && r.path == "/oauth/token") {
                refreshForms.append(r.form);
                return mockJson(200, R"({"access_token":"new-access","refresh_token":"new-refresh","id_token":"new-id-token","expires_in":3600})");
            }
            if (r.method == "GET" && r.path == "/usage") {
                const QByteArray authHdr = bearerOf(r);
                usageAuths.append(QString::fromUtf8(authHdr));
                usageAccountHeader = r.headers.value("chatgpt-account-id");
                if (authHdr == "Bearer new-access")
                    return mockJson(200, kCodexUsage);
                return mockJson(401, R"({"error":"expired"})");
            }
            return mockJson(404, "{}");
        };

        ProviderConfig cfg;
        cfg.id = "codex";
        cfg.type = "codex";
        cfg.name = "ChatGPT / Codex";
        cfg.secretKey = "aium-test-codex-unused";
        cfg.options.insert("usageUrl", mock.url("/usage"));
        cfg.options.insert("refreshUrl", mock.url("/oauth/token"));
        cfg.options.insert("authFile", authPath);
        cfg.options.insert("sessionsDir", tmp.path() + "/no-sessions");
        CodexProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(out.authStatus, QString("authorized"));
        QCOMPARE(out.connection, QString("online"));
        QCOMPARE(out.limits.size(), 2);
        QCOMPARE(refreshForms.size(), 1);
        QCOMPARE(refreshForms[0].value("grant_type"), QString("refresh_token"));
        QCOMPARE(refreshForms[0].value("client_id"), QString("app_EMoamEEZ73f0CkXaXp7hrann"));
        QCOMPARE(refreshForms[0].value("refresh_token"), QString("old-refresh"));
        QCOMPARE(usageAuths.size(), 1);
        QCOMPARE(usageAuths[0], QString("Bearer new-access"));
        QCOMPARE(usageAccountHeader, QString("acct-1"));

        struct stat st {};
        QCOMPARE(::stat(authPath.toLocal8Bit().constData(), &st), 0);
        QCOMPARE(int(st.st_mode & 0777), 0600);
        QFile f(authPath);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject updated = QJsonDocument::fromJson(f.readAll()).object();
        QCOMPARE(updated.value("auth_mode").toString(), QString("chatgpt"));
        QCOMPARE(updated.value("unknown_field").toString(), QString("keep-me"));
        QVERIFY(updated.value("last_refresh").toString() != "2020-01-01T00:00:00Z");
        const QJsonObject tokens = updated.value("tokens").toObject();
        QCOMPARE(tokens.value("access_token").toString(), QString("new-access"));
        QCOMPARE(tokens.value("refresh_token").toString(), QString("new-refresh"));
        QCOMPARE(tokens.value("id_token").toString(), QString("new-id-token"));
        QCOMPARE(tokens.value("account_id").toString(), QString("acct-1"));
        QCOMPARE(tokens.value("extra_token_field").toString(), QString("keep-token-field"));
    }

    void codexRefreshesOn401Once()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString authPath = tmp.path() + "/auth.json";
        const QJsonObject auth{
            {"auth_mode", "chatgpt"},
            {"tokens", QJsonObject{{"access_token", "opaque-old"}, {"refresh_token", "r1"}, {"account_id", "acct-2"}}},
        };
        QVERIFY(writeFile(authPath, QJsonDocument(auth).toJson(QJsonDocument::Compact)));

        MockHttp mock;
        QVERIFY(mock.start());
        int refreshCalls = 0;
        QStringList usageAuths;
        QString refreshTokenSeen;
        mock.handler = [&](const MockHttp::Request &r) {
            if (r.method == "POST" && r.path == "/oauth/token") {
                ++refreshCalls;
                refreshTokenSeen = r.form.value("refresh_token");
                return mockJson(200, R"({"access_token":"new-access-2","refresh_token":"r2","expires_in":3600})");
            }
            if (r.method == "GET" && r.path == "/usage") {
                const QByteArray authHdr = bearerOf(r);
                usageAuths.append(QString::fromUtf8(authHdr));
                if (authHdr == "Bearer new-access-2")
                    return mockJson(200, kCodexUsage);
                return mockJson(401, R"({"error":"unauthorized"})");
            }
            return mockJson(404, "{}");
        };

        ProviderConfig cfg;
        cfg.id = "codex";
        cfg.type = "codex";
        cfg.name = "ChatGPT / Codex";
        cfg.secretKey = "aium-test-codex-unused";
        cfg.options.insert("usageUrl", mock.url("/usage"));
        cfg.options.insert("refreshUrl", mock.url("/oauth/token"));
        cfg.options.insert("authFile", authPath);
        cfg.options.insert("sessionsDir", tmp.path() + "/no-sessions");
        CodexProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(out.authStatus, QString("authorized"));
        QCOMPARE(refreshCalls, 1);
        QCOMPARE(refreshTokenSeen, QString("r1"));
        QCOMPARE(usageAuths.size(), 2);
        QCOMPARE(usageAuths[0], QString("Bearer opaque-old"));
        QCOMPARE(usageAuths[1], QString("Bearer new-access-2"));
        QFile f(authPath);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject tokens = QJsonDocument::fromJson(f.readAll()).object().value("tokens").toObject();
        QCOMPARE(tokens.value("access_token").toString(), QString("new-access-2"));
        QCOMPARE(tokens.value("refresh_token").toString(), QString("r2"));
        QCOMPARE(tokens.value("account_id").toString(), QString("acct-2"));
    }

    void codexInvalidGrantLeavesAuthUntouched()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString authPath = tmp.path() + "/auth.json";
        const QString expiredJwt = jwtWithExp(QDateTime::currentSecsSinceEpoch() - 3600);
        const QJsonObject auth{
            {"auth_mode", "chatgpt"},
            {"unknown_field", "keep-me"},
            {"tokens", QJsonObject{{"access_token", expiredJwt}, {"refresh_token", "bad-refresh"}, {"account_id", "acct-3"}}},
            {"last_refresh", "2020-01-01T00:00:00Z"},
        };
        const QByteArray original = QJsonDocument(auth).toJson(QJsonDocument::Indented);
        QVERIFY(writeFile(authPath, original));

        MockHttp mock;
        QVERIFY(mock.start());
        int refreshCalls = 0;
        int usageCalls = 0;
        mock.handler = [&](const MockHttp::Request &r) {
            if (r.method == "POST" && r.path == "/oauth/token") {
                ++refreshCalls;
                return mockJson(400, R"({"error":"invalid_grant","error_description":"refresh token expired"})");
            }
            if (r.method == "GET" && r.path == "/usage") {
                ++usageCalls;
                return mockJson(200, kCodexUsage);
            }
            return mockJson(404, "{}");
        };

        ProviderConfig cfg;
        cfg.id = "codex";
        cfg.type = "codex";
        cfg.name = "ChatGPT / Codex";
        cfg.secretKey = "aium-test-codex-unused";
        cfg.options.insert("usageUrl", mock.url("/usage"));
        cfg.options.insert("refreshUrl", mock.url("/oauth/token"));
        cfg.options.insert("authFile", authPath);
        cfg.options.insert("sessionsDir", tmp.path() + "/no-sessions");
        CodexProvider p(cfg, nullptr);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(out.authStatus, QString("expired"));
        QCOMPARE(out.connection, QString("error"));
        QCOMPARE(out.error, QString("Codex authorization expired. Sign in again."));
        QVERIFY(!out.error.contains("invalid_grant"));
        QVERIFY(out.unavailable.join(" ").contains("invalid_grant"));
        QCOMPARE(refreshCalls, 1);
        QCOMPARE(usageCalls, 0);
        QFile f(authPath);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), original);
    }

    void codexExplicitSecretStillWorks()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        SecretStore secrets;
        const QString key = QStringLiteral("aium-test-codex-secret");
        QString err;
        QVERIFY2(secrets.set(key, QStringLiteral("stored-access"), &err), qPrintable(err));

        MockHttp mock;
        QVERIFY(mock.start());
        QString seenAuth;
        mock.handler = [&](const MockHttp::Request &r) {
            if (r.method == "GET" && r.path == "/usage") {
                seenAuth = QString::fromUtf8(bearerOf(r));
                if (seenAuth == "Bearer stored-access")
                    return mockJson(200, kCodexUsage);
                return mockJson(401, R"({"error":"unauthorized"})");
            }
            return mockJson(404, "{}");
        };
        ProviderConfig cfg;
        cfg.id = "codex";
        cfg.type = "codex";
        cfg.name = "ChatGPT / Codex";
        cfg.secretKey = key;
        cfg.options.insert("usageUrl", mock.url("/usage"));
        cfg.options.insert("refreshUrl", mock.url("/oauth/token"));
        cfg.options.insert("authFile", tmp.path() + "/absent-auth.json");
        cfg.options.insert("sessionsDir", tmp.path() + "/no-sessions");
        CodexProvider p(cfg, &secrets);
        const ProviderSnapshot out = runFetch(p);
        QCOMPARE(out.authStatus, QString("authorized"));
        QCOMPARE(out.limits.size(), 2);
        QCOMPARE(seenAuth, QString("Bearer stored-access"));
        QVERIFY(secrets.remove(key));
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
