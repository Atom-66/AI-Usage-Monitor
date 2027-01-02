#include "core/historystore.h"
#include "core/notifications.h"
#include "core/model.h"
#include "providers/helpers.h"
#include "providers/providers.h"

#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QtTest>

using namespace aium;

struct InjectedLimitRow {
    QString provider;
    QString limit;
    qint64 ts = 0;
    double percent = 0;
    qint64 reset = 0;
    bool hasReset = false;
};

static bool injectLimitRows(const QString &path, const QVector<InjectedLimitRow> &rows)
{
    bool ok = true;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "inject_limit_rows");
        db.setDatabaseName(path);
        if (!db.open())
            ok = false;
        if (ok) {
            QSqlQuery q(db);
            q.prepare("INSERT INTO limit_history(provider_id, limit_id, ts, percent, resets_at) VALUES(?,?,?,?,?)");
            for (const auto &r : rows) {
                q.addBindValue(r.provider);
                q.addBindValue(r.limit);
                q.addBindValue(r.ts);
                q.addBindValue(r.percent);
                q.addBindValue(r.hasReset ? QVariant(r.reset) : QVariant());
                if (!(ok = q.exec()))
                    break;
            }
            db.close();
        }
    }
    QSqlDatabase::removeDatabase("inject_limit_rows");
    return ok;
}

class TestHistory : public QObject {
    Q_OBJECT
private slots:
    void historyAndExport()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + "/history.db";
        HistoryStore store(path);
        QString err;
        QVERIFY2(store.open(&err), qPrintable(err));

        ProviderSnapshot s;
        s.id = "opencode-go";
        s.type = "opencode-go";
        s.name = "OpenCode Go";
        LimitInfo l = percentLimit("rolling", "5-hour limit", "subscription", "rolling", 17,
                                   QDateTime::currentDateTimeUtc().addSecs(3600),
                                   "live", "high");
        s.limits.append(l);
        DailyPoint d;
        d.date = QDate::currentDate();
        d.model = "deepseek-v4.1-flash";
        d.inputTokens = 1000;
        d.outputTokens = 200;
        d.requests = 5;
        d.cost = 0.25;
        d.currency = "USD";
        s.daily.append(d);
        store.recordSnapshot(s);

        const QJsonObject stats = store.historyStats(30);
        QCOMPARE(stats.value("daily").toArray().size(), 1);
        QCOMPARE(stats.value("daily").toArray().first().toObject().value("inputTokens").toDouble(), 1000.0);
        QCOMPARE(stats.value("providers").toArray().first().toObject().value("provider").toString(), QString("opencode-go"));
        QCOMPARE(stats.value("models").toArray().first().toObject().value("model").toString(), QString("deepseek-v4.1-flash"));
        QCOMPARE(stats.value("limits").toArray().size(), 1);

        const QString exportPath = dir.path() + "/export.json";
        QVERIFY(store.exportHistory(exportPath, 30, &err));
        QFile f(exportPath);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(QJsonDocument::fromJson(f.readAll()).isObject());

        // Cache round-trip
        QJsonObject cache{{"providers", QJsonArray{}}};
        store.saveSnapshotCache(cache);
        QCOMPARE(store.loadSnapshotCache().value("providers").toArray().size(), 0);
    }

    void notificationDedupeAndReset()
    {
        QTemporaryDir dir;
        HistoryStore store(dir.path() + "/history.db");
        QVERIFY(store.open());
        NotificationEngine engine(&store);
        ProviderConfig cfg;
        cfg.id = "opencode-go";
        cfg.type = "opencode-go";
        AppSettings settings;
        settings.notificationsEnabled = true;

        ProviderSnapshot prev;
        prev.id = "opencode-go";
        prev.authStatus = "authorized";
        LimitInfo pl = percentLimit("rolling", "5-hour limit", "subscription", "rolling", 50,
                                    QDateTime::fromSecsSinceEpoch(1797900000, QTimeZone::UTC), "live");
        prev.limits.append(pl);

        ProviderSnapshot s = prev;
        s.limits[0].percent = 85;
        s.limits[0].used = 85;
        s.limits[0].remaining = 15;
        s.limits[0].hasPercent = true;

        const auto events1 = engine.evaluate(s, cfg, settings, &prev);
        QCOMPARE(events1.size(), 1);
        QCOMPARE(events1[0].kind, QString("threshold"));
        engine.confirmSent(events1[0]);
        const auto events2 = engine.evaluate(s, cfg, settings, &prev);
        QCOMPARE(events2.size(), 0); // deduped

        // Exhausted gets its own notification.
        ProviderSnapshot s100 = s;
        s100.limits[0].percent = 100;
        s100.limits[0].used = 100;
        s100.limits[0].remaining = 0;
        const auto events3 = engine.evaluate(s100, cfg, settings, &s);
        QCOMPARE(events3.size(), 1);
        QCOMPARE(events3[0].kind, QString("exhausted"));
        engine.confirmSent(events3[0]);

        // Reset: new reset timestamp with previous high usage -> reset notification.
        ProviderSnapshot after = prev;
        after.limits[0].resetsAt = QDateTime::fromSecsSinceEpoch(1797936000, QTimeZone::UTC);
        after.limits[0].percent = 1;
        const auto events4 = engine.evaluate(after, cfg, settings, &s100);
        QCOMPARE(events4.size(), 1);
        QCOMPARE(events4[0].kind, QString("reset"));
        engine.confirmSent(events4[0]);

        // Low balance and renewal and auth loss.
        ProviderSnapshot bal = prev;
        bal.hasBalance = true;
        bal.balanceAmount = 1.0;
        bal.balanceCurrency = "USD";
        bal.subscription.renewsAt = QDateTime::currentDateTimeUtc().addSecs(2 * 86400);
        bal.authStatus = "expired";
        cfg.lowBalanceThreshold = 5.0;
        const auto events5 = engine.evaluate(bal, cfg, settings, &prev);
        QCOMPARE(events5.size(), 3);
        for (const auto &e : events5)
            engine.confirmSent(e);
        const auto events6 = engine.evaluate(bal, cfg, settings, &prev);
        QCOMPARE(events6.size(), 0);

        // Disabled notifications produce nothing.
        settings.notificationsEnabled = false;
        engine.resetDedupe();
        QCOMPARE(engine.evaluate(bal, cfg, settings, &prev).size(), 0);
    }

    void notificationCandidatesWaitForDeliveryConfirmation()
    {
        QTemporaryDir dir;
        HistoryStore store(dir.path() + "/history.db");
        QVERIFY(store.open());
        NotificationEngine engine(&store);
        ProviderConfig cfg;
        cfg.id = "opencode-go";
        cfg.type = "opencode-go";
        AppSettings settings;
        settings.notificationsEnabled = true;
        settings.language = "en";

        ProviderSnapshot prev;
        prev.id = "opencode-go";
        prev.name = "OpenCode Go";
        prev.authStatus = "authorized";
        LimitInfo pl = percentLimit("rolling", "5-hour limit", "subscription", "rolling", 50,
                                    QDateTime::fromSecsSinceEpoch(1797900000, QTimeZone::UTC), "live");
        prev.limits.append(pl);
        ProviderSnapshot s = prev;
        s.limits[0].percent = 85;
        s.limits[0].used = 85;
        s.limits[0].remaining = 15;
        s.limits[0].hasPercent = true;

        // A candidate is reported on every evaluation until delivery is confirmed.
        const auto first = engine.evaluate(s, cfg, settings, &prev);
        QCOMPARE(first.size(), 1);
        QVERIFY(!store.wasNotificationSent(first[0].key));
        const auto retry = engine.evaluate(s, cfg, settings, &prev);
        QCOMPARE(retry.size(), 1);
        QCOMPARE(retry[0].key, first[0].key);
        QVERIFY(!store.wasNotificationSent(first[0].key));
        engine.confirmSent(first[0]);
        QVERIFY(store.wasNotificationSent(first[0].key));
        QCOMPARE(engine.evaluate(s, cfg, settings, &prev).size(), 0);
    }

    void notificationContentIsLocalized()
    {
        ProviderConfig cfg;
        cfg.id = "opencode-go";
        cfg.type = "opencode-go";
        cfg.lowBalanceThreshold = 5.0;
        ProviderSnapshot prev;
        prev.id = "opencode-go";
        prev.type = "opencode-go";
        prev.name = "OpenCode Go";
        prev.authStatus = "authorized";
        LimitInfo pl = percentLimit("rolling", "5-hour limit", "subscription", "rolling", 50,
                                    QDateTime::fromSecsSinceEpoch(1797900000, QTimeZone::UTC), "live");
        prev.limits.append(pl);

        auto eventsFor = [&](const QString &language, const ProviderSnapshot &snap,
                             const ProviderSnapshot *previous, AppSettings *outSettings) {
            QTemporaryDir dir;
            HistoryStore store(dir.path() + "/history.db");
            store.open();
            NotificationEngine engine(&store);
            AppSettings settings;
            settings.notificationsEnabled = true;
            settings.language = language;
            if (outSettings)
                *outSettings = settings;
            return engine.evaluate(snap, cfg, settings, previous);
        };

        ProviderSnapshot threshold = prev;
        threshold.limits[0].percent = 85;
        threshold.limits[0].used = 85;
        threshold.limits[0].remaining = 15;
        threshold.limits[0].hasPercent = true;

        ProviderSnapshot exhausted = threshold;
        exhausted.limits[0].percent = 100;
        exhausted.limits[0].used = 100;
        exhausted.limits[0].remaining = 0;

        ProviderSnapshot rich = prev;
        rich.hasBalance = true;
        rich.balanceAmount = 1.0;
        rich.balanceCurrency = "USD";
        rich.subscription.renewsAt = QDateTime::currentDateTimeUtc().addSecs(2 * 86400);
        rich.authStatus = "expired";

        const auto plT = eventsFor("pl", threshold, &prev, nullptr);
        QCOMPARE(plT.size(), 1);
        QVERIFY2(plT[0].title.contains("OpenCode Go: 85%"), qPrintable(plT[0].title));
        QVERIFY2(plT[0].body.contains("wykorzystano 85%"), qPrintable(plT[0].body));

        const auto plE = eventsFor("pl", exhausted, &threshold, nullptr);
        QCOMPARE(plE.size(), 1);
        QVERIFY2(plE[0].title.contains("limit wyczerpany"), qPrintable(plE[0].title));
        QVERIFY2(plE[0].body.contains("wykorzystano 100%"), qPrintable(plE[0].body));

        const auto plRich = eventsFor("pl", rich, &prev, nullptr);
        QCOMPARE(plRich.size(), 3);
        QString lowBody, renewalTitle, renewalBody, authTitle;
        for (const auto &e : plRich) {
            if (e.kind == "low_balance")
                lowBody = e.body;
            else if (e.kind == "renewal") {
                renewalTitle = e.title;
                renewalBody = e.body;
            } else if (e.kind == "auth")
                authTitle = e.title;
        }
        QVERIFY2(lowBody.contains("Pozostałe saldo: 1.00 USD (próg 5.00)."), qPrintable(lowBody));
        QVERIFY2(renewalTitle.contains("subskrypcja wkrótce się odnowi"), qPrintable(renewalTitle));
        QVERIFY2(renewalBody.contains("odnawia się"), qPrintable(renewalBody));
        QVERIFY2(QRegularExpression("\\d{2}\\.\\d{2}\\.\\d{4} \\d{2}:\\d{2}").match(renewalBody).hasMatch(),
                 qPrintable(renewalBody));
        QVERIFY2(authTitle.contains("utracono autoryzację"), qPrintable(authTitle));

        const auto enT = eventsFor("en", threshold, &prev, nullptr);
        QCOMPARE(enT.size(), 1);
        QVERIFY2(enT[0].title.contains("OpenCode Go at 85%"), qPrintable(enT[0].title));
        QVERIFY2(enT[0].body.contains("5-hour limit is at 85%"), qPrintable(enT[0].body));

        const auto enE = eventsFor("en", exhausted, &threshold, nullptr);
        QCOMPARE(enE.size(), 1);
        QVERIFY2(enE[0].title.contains("limit exhausted"), qPrintable(enE[0].title));
        QVERIFY2(enE[0].body.contains("is at 100%"), qPrintable(enE[0].body));

        const auto enRich = eventsFor("en", rich, &prev, nullptr);
        QCOMPARE(enRich.size(), 3);
        for (const auto &e : enRich) {
            if (e.kind == "low_balance")
                QVERIFY2(e.body.contains("Remaining balance: 1.00 USD (threshold 5.00)."), qPrintable(e.body));
            else if (e.kind == "renewal") {
                QVERIFY2(e.title.contains("subscription renews soon"), qPrintable(e.title));
                QVERIFY2(QRegularExpression("\\d{4}-\\d{2}-\\d{2} \\d{2}:\\d{2}").match(e.body).hasMatch(),
                         qPrintable(e.body));
            } else if (e.kind == "auth")
                QVERIFY2(e.title.contains("authorization lost"), qPrintable(e.title));
        }
    }

    void forecastIsEstimated()
    {
        QTemporaryDir dir;
        const QString path = dir.path() + "/history.db";
        HistoryStore store(path);
        QVERIFY(store.open());
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "inject_history");
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery q(db);
            q.prepare("INSERT INTO limit_history(provider_id, limit_id, ts, percent, resets_at) VALUES(?,?,?,?,?)");
            for (int i = 0; i < 2; ++i) {
                q.addBindValue("opencode-go");
                q.addBindValue("opencode-rolling");
                q.addBindValue(now - 600 + i * 600);
                q.addBindValue(10.0 + i * 30.0);
                q.addBindValue(now + 3600);
                QVERIFY(q.exec());
            }
            db.close();
        }
        QSqlDatabase::removeDatabase("inject_history");
        const QJsonObject stats = store.historyStats(30);
        const QJsonArray fc = stats.value("forecast").toArray();
        QCOMPARE(fc.size(), 1);
        QCOMPARE(fc.first().toObject().value("estimated").toBool(), true);
        QVERIFY(fc.first().toObject().value("estimatedExhaustionAt").toString().startsWith("20"));
    }

    void cumulativeModelTotalsAreNotDailyUsage()
    {
        QTemporaryDir dir;
        const QString path = dir.path() + "/history.db";
        HistoryStore store(path);
        QVERIFY(store.open());

        // Month-to-date per-model aggregates with no real daily series (Copilot-like providers).
        ProviderSnapshot s;
        s.id = "github-copilot";
        s.type = "copilot";
        s.name = "GitHub Copilot";
        s.hasTokens = true;
        s.inputTokens = 5000;
        s.outputTokens = 9000;
        s.hasCosts = true;
        s.costMonth = 4.20;
        ModelUsage m1;
        m1.model = "GPT-5";
        m1.inputTokens = 2000;
        m1.outputTokens = 3000;
        m1.requests = 7;
        m1.cost = 1.20;
        m1.currency = "USD";
        ModelUsage m2;
        m2.model = "Claude Sonnet";
        m2.inputTokens = 3000;
        m2.outputTokens = 6000;
        m2.requests = 9;
        m2.cost = 3.00;
        m2.currency = "USD";
        s.models = {m1, m2};
        QVERIFY(s.daily.isEmpty());

        store.recordSnapshot(s);

        // Nothing may be written into daily_usage, and historyStats().daily stays empty.
        QSqlQuery check(QSqlDatabase::database("aium_history"));
        QVERIFY(check.exec("SELECT COUNT(*) FROM daily_usage"));
        QVERIFY(check.next());
        QCOMPARE(check.value(0).toInt(), 0);
        const QJsonObject stats = store.historyStats(30);
        QCOMPARE(stats.value("daily").toArray().size(), 0);
        QCOMPARE(stats.value("providers").toArray().size(), 0);
        QCOMPARE(stats.value("models").toArray().size(), 0);
    }

    void copilotSnapshotHasNoDailyUsage()
    {
        QTemporaryDir dir;
        const QString path = dir.path() + "/history.db";
        HistoryStore store(path);
        QVERIFY(store.open());

        ProviderSnapshot s;
        s.id = "github-copilot";
        s.type = "copilot";
        s.name = "GitHub Copilot";
        const QJsonDocument doc = QJsonDocument::fromJson(R"({"timePeriod":{"year":2026,"month":12},
            "usageItems":[
              {"product":"Copilot","sku":"Copilot AI Credits","model":"GPT-5","unitType":"ai-credits",
               "grossQuantity":2.5,"grossAmount":0.025,"netAmount":0.015,
               "tokenInput":100,"tokenOutput":400,"tokenCacheRead":50},
              {"product":"Copilot","sku":"Copilot AI Credits","model":"Claude Sonnet","unitType":"ai-credits",
               "grossQuantity":1.5,"grossAmount":0.015,"netAmount":0.005,
               "tokenInput":10,"tokenOutput":20}]})");
        CopilotProvider::parseAiCreditUsage(doc, s);
        // Snapshot metadata is preserved even though no daily series exists.
        QVERIFY(s.hasTokens);
        QCOMPARE(s.inputTokens, qint64(110));
        QCOMPARE(s.outputTokens, qint64(420));
        QVERIFY(s.hasCosts);
        QVERIFY(qAbs(s.costMonth - 0.02) < 1e-9);
        QCOMPARE(s.models.size(), 2);
        QVERIFY(s.daily.isEmpty());

        store.recordSnapshot(s);
        store.recordSnapshot(s); // repeated polling must not accumulate rows

        QSqlQuery check(QSqlDatabase::database("aium_history"));
        QVERIFY(check.exec("SELECT COUNT(*) FROM daily_usage"));
        QVERIFY(check.next());
        QCOMPARE(check.value(0).toInt(), 0);
        QCOMPARE(store.historyStats(30).value("daily").toArray().size(), 0);
    }

    void realDailyOverwritesSameDayAndZeroRowsIgnored()
    {
        QTemporaryDir dir;
        const QString path = dir.path() + "/history.db";
        HistoryStore store(path);
        QVERIFY(store.open());

        const QDate today = QDate::currentDate();
        ProviderSnapshot s;
        s.id = "opencode-go";
        s.type = "opencode-go";
        s.name = "OpenCode Go";
        DailyPoint d;
        d.date = today;
        d.model = "deepseek-v4.1-flash";
        d.inputTokens = 1000;
        d.outputTokens = 200;
        d.requests = 5;
        d.cost = 0.25;
        d.currency = "USD";
        s.daily = {d};
        store.recordSnapshot(s);
        QCOMPARE(store.historyStats(30).value("daily").toArray().first().toObject()
                     .value("inputTokens").toDouble(), 1000.0);

        // Same day, refreshed values: UPSERT replaces the row.
        s.daily[0].inputTokens = 1500;
        s.daily[0].outputTokens = 300;
        s.daily[0].requests = 8;
        s.daily[0].cost = 0.40;
        store.recordSnapshot(s);
        const QJsonArray daily = store.historyStats(30).value("daily").toArray();
        QCOMPARE(daily.size(), 1);
        QCOMPARE(daily.first().toObject().value("inputTokens").toDouble(), 1500.0);
        QCOMPARE(daily.first().toObject().value("outputTokens").toDouble(), 300.0);
        QCOMPARE(daily.first().toObject().value("cost").toDouble(), 0.40);

        // An all-zero / invalid-date snapshot must not wipe the existing day.
        ProviderSnapshot bogus;
        bogus.id = "opencode-go";
        bogus.type = "opencode-go";
        DailyPoint zero;
        zero.date = today;
        zero.model = "deepseek-v4.1-flash";
        DailyPoint invalid;
        invalid.date = QDate();
        invalid.model = "deepseek-v4.1-flash";
        invalid.inputTokens = 999;
        bogus.daily = {zero, invalid};
        store.recordSnapshot(bogus);
        const QJsonArray after = store.historyStats(30).value("daily").toArray();
        QCOMPARE(after.size(), 1);
        QCOMPARE(after.first().toObject().value("inputTokens").toDouble(), 1500.0);
        QSqlQuery check(QSqlDatabase::database("aium_history"));
        QVERIFY(check.exec("SELECT COUNT(*) FROM daily_usage"));
        QVERIFY(check.next());
        QCOMPARE(check.value(0).toInt(), 1);
    }

    void costsAreGroupedByCurrency()
    {
        QTemporaryDir dir;
        const QString path = dir.path() + "/history.db";
        HistoryStore store(path);
        QVERIFY(store.open());

        const QDate today = QDate::currentDate();
        ProviderSnapshot usd;
        usd.id = "provider-usd";
        usd.type = "openai";
        usd.name = "USD Provider";
        DailyPoint d1;
        d1.date = today;
        d1.model = "shared-model";
        d1.inputTokens = 100;
        d1.outputTokens = 10;
        d1.requests = 1;
        d1.cost = 1.25;
        d1.currency = "USD";
        usd.daily = {d1};

        ProviderSnapshot eur;
        eur.id = "provider-eur";
        eur.type = "openrouter";
        eur.name = "EUR Provider";
        DailyPoint d2;
        d2.date = today;
        d2.model = "shared-model";
        d2.inputTokens = 200;
        d2.outputTokens = 20;
        d2.requests = 2;
        d2.cost = 2.00;
        d2.currency = "EUR";
        eur.daily = {d2};

        store.recordSnapshot(usd);
        store.recordSnapshot(eur);

        const QJsonObject stats = store.historyStats(30);
        const QJsonArray daily = stats.value("daily").toArray();
        QCOMPARE(daily.size(), 2);
        for (const auto &v : daily) {
            const QJsonObject row = v.toObject();
            const QString cur = row.value("currency").toString();
            if (cur == "USD")
                QCOMPARE(row.value("cost").toDouble(), 1.25);
            else if (cur == "EUR")
                QCOMPARE(row.value("cost").toDouble(), 2.00);
            else
                QFAIL("daily row without currency");
            QVERIFY(qAbs(row.value("cost").toDouble() - 3.25) > 1e-9);
        }

        const QJsonArray providers = stats.value("providers").toArray();
        QCOMPARE(providers.size(), 2);
        for (const auto &v : providers) {
            const QJsonObject row = v.toObject();
            QVERIFY(row.value("cost").toDouble() < 3.0);
            if (row.value("provider").toString() == "provider-usd") {
                QCOMPARE(row.value("currency").toString(), QString("USD"));
                QCOMPARE(row.value("cost").toDouble(), 1.25);
            } else {
                QCOMPARE(row.value("provider").toString(), QString("provider-eur"));
                QCOMPARE(row.value("currency").toString(), QString("EUR"));
                QCOMPARE(row.value("cost").toDouble(), 2.00);
            }
        }

        const QJsonArray models = stats.value("models").toArray();
        QCOMPARE(models.size(), 2);
        double usdModelCost = -1.0;
        double eurModelCost = -1.0;
        for (const auto &v : models) {
            const QJsonObject row = v.toObject();
            QCOMPARE(row.value("model").toString(), QString("shared-model"));
            if (row.value("currency").toString() == "USD")
                usdModelCost = row.value("cost").toDouble();
            else if (row.value("currency").toString() == "EUR")
                eurModelCost = row.value("cost").toDouble();
        }
        QCOMPARE(usdModelCost, 1.25);
        QCOMPARE(eurModelCost, 2.00);
    }

    void limitRangeStartsAtLocalMidnight()
    {
        QTemporaryDir dir;
        const QString path = dir.path() + "/history.db";
        HistoryStore store(path);
        QVERIFY(store.open());

        const QDate fromDate = QDate::currentDate().addDays(-6);
        const qint64 localMidnight = QDateTime(fromDate, QTime(0, 0), QTimeZone::systemTimeZone())
                                         .toSecsSinceEpoch();
        const qint64 reset = QDateTime::currentSecsSinceEpoch() + 3 * 86400;
        QVERIFY(injectLimitRows(path, {
            {"midnight-provider", "weekly", localMidnight - 1, 11.0, reset, true},
            {"midnight-provider", "weekly", localMidnight, 22.0, reset, true},
        }));

        const QJsonObject stats = store.historyStats(7);
        const QJsonArray limits = stats.value("limits").toArray();
        QCOMPARE(limits.size(), 1);
        const QJsonArray points = limits.first().toObject().value("points").toArray();
        QCOMPARE(points.size(), 1);
        QCOMPARE(qint64(points.first().toObject().value("ts").toDouble()), localMidnight);
        QCOMPARE(points.first().toObject().value("percent").toDouble(), 22.0);
    }

    void weeklyResetProducesForecastFromCurrentPeriodOnly()
    {
        QTemporaryDir dir;
        const QString path = dir.path() + "/history.db";
        HistoryStore store(path);
        QVERIFY(store.open());

        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const qint64 reset = now + 3 * 86400; // weekly window resets in three days
        QVERIFY(injectLimitRows(path, {
            {"opencode-go", "opencode-weekly", now - 1200, 10.0, reset, true},
            {"opencode-go", "opencode-weekly", now, 40.0, reset, true},
        }));

        QJsonObject stats = store.historyStats(30);
        QJsonArray fc = stats.value("forecast").toArray();
        QCOMPARE(fc.size(), 1);
        QCOMPARE(fc.first().toObject().value("estimated").toBool(), true);
        QCOMPARE(fc.first().toObject().value("percent").toDouble(), 40.0);

        // Previous period samples with an older reset timestamp must not affect the projection.
        const qint64 prevReset = now - 4 * 86400;
        QVERIFY(injectLimitRows(path, {
            {"opencode-go", "opencode-weekly", prevReset - 3600, 90.0, prevReset, true},
            {"opencode-go", "opencode-weekly", prevReset - 1800, 95.0, prevReset, true},
        }));
        stats = store.historyStats(30);
        fc = stats.value("forecast").toArray();
        QCOMPARE(fc.size(), 1);
        QCOMPARE(fc.first().toObject().value("percent").toDouble(), 40.0);
        QCOMPARE(stats.value("limits").toArray().first().toObject().value("points").toArray().size(), 4);
    }

    void monthlyResetProducesForecastFromCurrentPeriodOnly()
    {
        QTemporaryDir dir;
        const QString path = dir.path() + "/history.db";
        HistoryStore store(path);
        QVERIFY(store.open());

        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const qint64 reset = now + 20 * 86400; // monthly window resets in twenty days
        QVERIFY(injectLimitRows(path, {
            {"anthropic", "monthly", now - 600, 10.0, reset, true},
            {"anthropic", "monthly", now, 30.0, reset, true},
        }));

        QJsonObject stats = store.historyStats(30);
        QJsonArray fc = stats.value("forecast").toArray();
        QCOMPARE(fc.size(), 1);
        const QJsonObject f0 = fc.first().toObject();
        QCOMPARE(f0.value("provider").toString(), QString("anthropic"));
        QCOMPARE(f0.value("limit").toString(), QString("monthly"));
        QCOMPARE(f0.value("percent").toDouble(), 30.0);
        QCOMPARE(f0.value("estimated").toBool(), true);
        // 20% per 600 s -> remaining 70% takes 2100 s from the newest sample.
        const QString expectedEta = QDateTime::fromSecsSinceEpoch(now + 2100, QTimeZone::UTC).toString(Qt::ISODate);
        QCOMPARE(f0.value("estimatedExhaustionAt").toString(), expectedEta);

        // Samples from the previous monthly reset period must not affect the projection.
        const qint64 prevReset = now - 10 * 86400;
        QVERIFY(injectLimitRows(path, {
            {"anthropic", "monthly", prevReset - 86400, 80.0, prevReset, true},
            {"anthropic", "monthly", prevReset - 600, 90.0, prevReset, true},
        }));
        stats = store.historyStats(30);
        fc = stats.value("forecast").toArray();
        QCOMPARE(fc.size(), 1);
        QCOMPARE(fc.first().toObject().value("percent").toDouble(), 30.0);
        QCOMPARE(fc.first().toObject().value("estimatedExhaustionAt").toString(), expectedEta);
        QCOMPARE(stats.value("limits").toArray().first().toObject().value("points").toArray().size(), 4);

        // A projection that would finish after the current reset boundary is not shown.
        const qint64 nearReset = now + 3600; // one hour left, but rate needs 53400 s
        QVERIFY(injectLimitRows(path, {
            {"slow-provider", "monthly-slow", now - 600, 10.0, nearReset, true},
            {"slow-provider", "monthly-slow", now, 11.0, nearReset, true},
        }));
        stats = store.historyStats(30);
        fc = stats.value("forecast").toArray();
        QCOMPARE(fc.size(), 1);
        QCOMPARE(fc.first().toObject().value("provider").toString(), QString("anthropic"));
    }

    void downsampleKeepsLastPoint()
    {
        QTemporaryDir dir;
        const QString path = dir.path() + "/history.db";
        HistoryStore store(path);
        QVERIFY(store.open());

        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const qint64 reset = now + 3 * 86400;
        QVector<InjectedLimitRow> rows;
        rows.reserve(300);
        for (int i = 0; i < 300; ++i) {
            InjectedLimitRow r;
            r.provider = "opencode-go";
            r.limit = "opencode-weekly";
            r.ts = now - 300 + i;
            r.percent = double(i + 1);
            r.reset = reset;
            r.hasReset = true;
            rows.append(r);
        }
        QVERIFY(injectLimitRows(path, rows));

        const QJsonArray limits = store.historyStats(30).value("limits").toArray();
        QCOMPARE(limits.size(), 1);
        const QJsonArray points = limits.first().toObject().value("points").toArray();
        QVERIFY(points.size() > 1);
        QVERIFY(points.size() <= 120);
        QCOMPARE(points.first().toObject().value("percent").toDouble(), 1.0);
        const QJsonObject last = points.last().toObject();
        QCOMPARE(last.value("percent").toDouble(), 300.0);
        QCOMPARE(qint64(last.value("ts").toDouble()), now - 1);
    }

    void pruneOldRows()
    {
        QTemporaryDir dir;
        const QString path = dir.path() + "/history.db";
        HistoryStore store(path);
        QVERIFY(store.open());
        const qint64 old = QDateTime::currentSecsSinceEpoch() - 40 * 86400;
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "inject_prune");
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery q(db);
            q.prepare("INSERT INTO limit_history(provider_id, limit_id, ts, percent) VALUES('p','l',?,50)");
            q.addBindValue(old);
            QVERIFY(q.exec());
            db.close();
        }
        QSqlDatabase::removeDatabase("inject_prune");
        store.prune(30);
        QSqlQuery check(QSqlDatabase::database("aium_history"));
        QVERIFY(check.exec("SELECT COUNT(*) FROM limit_history"));
        QVERIFY(check.next());
        QCOMPARE(check.value(0).toInt(), 0);
    }
};

QTEST_MAIN(TestHistory)
#include "test_history.moc"
