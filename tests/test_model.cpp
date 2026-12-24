#include "core/model.h"
#include "core/settings.h"

#include <QJsonDocument>
#include <QtTest>

using namespace aium;

class TestModel : public QObject {
    Q_OBJECT
private slots:
    void snapshotRoundTrip()
    {
        ProviderSnapshot s;
        s.id = "opencode-go";
        s.type = "opencode-go";
        s.name = "OpenCode Go";
        s.connection = "online";
        s.authStatus = "authorized";
        s.confidence = "live";
        s.updatedAt = parseIso("2026-12-22T04:00:00Z");
        s.hasBalance = true;
        s.balanceAmount = 12.34;
        s.balanceCurrency = "USD";
        s.hasTokens = true;
        s.inputTokens = 1000;
        s.outputTokens = 200;
        s.subscription.name = "Go";
        s.subscription.hasPrice = true;
        s.subscription.price = 10;
        s.subscription.source = "manual";
        LimitInfo l;
        l.id = "rolling";
        l.name = "5-hour limit";
        l.scope = "subscription";
        l.window = "rolling";
        l.unit = "percent";
        l.source = "live";
        l.confidence = "high";
        l.hasPercent = true;
        l.hasUsed = true;
        l.hasRemaining = true;
        l.hasMax = true;
        l.used = 17;
        l.remaining = 83;
        l.max = 100;
        l.percent = 17;
        l.resetsAt = parseIso("2026-12-22T09:00:00Z");
        l.note = "ok";
        s.limits.append(l);
        s.unavailable.append("costs: none");
        s.details.append("some detail");
        s.extras.insert("activeTasks", 2);

        const QJsonObject o = s.toJson();
        const ProviderSnapshot back = ProviderSnapshot::fromJson(o);
        QCOMPARE(back.id, s.id);
        QCOMPARE(back.connection, s.connection);
        QCOMPARE(back.updatedAt.toUTC(), s.updatedAt.toUTC());
        QVERIFY(o.value("updatedAt").toString().endsWith('Z'));
        QVERIFY(o.value("limits").toArray().first().toObject().value("resetsAt").toString().endsWith('Z'));
        QCOMPARE(back.balanceAmount, 12.34);
        QCOMPARE(back.hasBalance, true);
        QCOMPARE(back.inputTokens, qint64(1000));
        QCOMPARE(back.limits.size(), 1);
        QCOMPARE(back.limits.first().id, QString("rolling"));
        QCOMPARE(back.limits.first().percent, 17.0);
        QCOMPARE(back.limits.first().resetsAt.toUTC(), l.resetsAt.toUTC());
        QCOMPARE(back.subscription.price, 10.0);
        QCOMPARE(back.subscription.source, QString("manual"));
        QCOMPARE(back.unavailable.size(), 1);
        QCOMPARE(back.extras.value("activeTasks").toInt(), 2);
    }

    void settingsRoundTrip()
    {
        AppSettings s;
        s.language = "pl";
        s.refreshSeconds = 600;
        s.showRemaining = true;
        s.exchangeRates.insert("EUR", 1.08);
        ProviderConfig p;
        p.id = "my-or";
        p.type = "openrouter";
        p.name = "OpenRouter";
        p.hiddenLimits.insert("budget-monthly");
        p.manualSubscription.insert("renewed", "x");
        s.providers.append(p);
        const QJsonObject o = s.toJson();
        const AppSettings back = AppSettings::fromJson(o);
        QCOMPARE(back.language, QString("pl"));
        QCOMPARE(back.refreshSeconds, 600);
        QCOMPARE(back.showRemaining, true);
        QCOMPARE(back.exchangeRates.value("EUR"), 1.08);
        QCOMPARE(back.providers.size(), 1);
        QCOMPARE(back.providers.first().hiddenLimits.contains("budget-monthly"), true);
    }

    void thresholdsAndFormatting()
    {
        QCOMPARE(colorForPercent(0, 60, 80, 95), QString("green"));
        QCOMPARE(colorForPercent(59.9, 60, 80, 95), QString("green"));
        QCOMPARE(colorForPercent(60, 60, 80, 95), QString("yellow"));
        QCOMPARE(colorForPercent(79.9, 60, 80, 95), QString("yellow"));
        QCOMPARE(colorForPercent(80, 60, 80, 95), QString("orange"));
        QCOMPARE(colorForPercent(94.9, 60, 80, 95), QString("orange"));
        QCOMPARE(colorForPercent(95, 60, 80, 95), QString("red"));
        QCOMPARE(colorForPercent(100, 60, 80, 95), QString("red"));
        QCOMPARE(formatDuration(0), QString("now"));
        QCOMPARE(formatDuration(59), QString("59s"));
        QCOMPARE(formatDuration(3660), QString("1h 1m"));
        QCOMPARE(formatDuration(90000), QString("1d 1h"));
    }

    void settingsValidation()
    {
        AppSettings s;
        s.refreshSeconds = 1;
        s.warnThreshold = 90;
        s.highThreshold = 80;
        s.criticalThreshold = 200;
        s.language = "de";
        const AppSettings v = s.withDefaults();
        QCOMPARE(v.refreshSeconds, 300);
        QCOMPARE(v.warnThreshold, 60);
        QCOMPARE(v.highThreshold, 80);
        QCOMPARE(v.criticalThreshold, 95);
        QCOMPARE(v.language, QString("en"));
    }
};

QTEST_MAIN(TestModel)
#include "test_model.moc"
