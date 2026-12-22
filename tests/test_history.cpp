#include "core/historystore.h"
#include "core/notifications.h"
#include "core/model.h"
#include "providers/helpers.h"

#include <QFile>
#include <QJsonDocument>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

using namespace aium;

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
                                    QDateTime::fromSecsSinceEpoch(1797900000, Qt::UTC), "live");
        prev.limits.append(pl);

        ProviderSnapshot s = prev;
        s.limits[0].percent = 85;
        s.limits[0].used = 85;
        s.limits[0].remaining = 15;
        s.limits[0].hasPercent = true;

        const auto events1 = engine.evaluate(s, cfg, settings, &prev);
        QCOMPARE(events1.size(), 1);
        QCOMPARE(events1[0].kind, QString("threshold"));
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

        // Reset: new reset timestamp with previous high usage -> reset notification.
        ProviderSnapshot after = prev;
        after.limits[0].resetsAt = QDateTime::fromSecsSinceEpoch(1797936000, Qt::UTC);
        after.limits[0].percent = 1;
        const auto events4 = engine.evaluate(after, cfg, settings, &s100);
        QCOMPARE(events4.size(), 1);
        QCOMPARE(events4[0].kind, QString("reset"));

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
        const auto events6 = engine.evaluate(bal, cfg, settings, &prev);
        QCOMPARE(events6.size(), 0);

        // Disabled notifications produce nothing.
        settings.notificationsEnabled = false;
        engine.resetDedupe();
        QCOMPARE(engine.evaluate(bal, cfg, settings, &prev).size(), 0);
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
