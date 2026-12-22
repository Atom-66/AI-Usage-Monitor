#include "providers/providers.h"
#include "providers/helpers.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QEventLoop>
#include <QTimer>
#include <QtTest>

using namespace aium;

static QJsonDocument jd(const char *s) { return QJsonDocument::fromJson(QByteArray(s)); }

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
