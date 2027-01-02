#include "core/model.h"
#include "core/settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>
#include <sys/stat.h>

using namespace aium;

namespace {
QByteArray readAll(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

mode_t modeOf(const QString &path)
{
    struct stat st {};
    if (::stat(QFile::encodeName(path).constData(), &st) != 0)
        return 0;
    return st.st_mode & 0777;
}

constexpr mode_t ownerOnlyFile() { return 0600; }
constexpr mode_t ownerOnlyDir() { return 0700; }
} // namespace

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

    void settingsValidationRangesAndWarnings()
    {
        // Valid boundaries are preserved without warnings.
        AppSettings ok;
        ok.refreshSeconds = 30;
        ok.historyRetentionDays = 1;
        ok.warnThreshold = 1;
        ok.highThreshold = 2;
        ok.criticalThreshold = 100;
        ok.exchangeRates.insert("USD", 0.0);
        ProviderConfig p;
        p.id = "p1";
        p.refreshSeconds = 86400;
        p.monthlyBudget = 0;
        p.lowBalanceThreshold = 0;
        ok.providers.append(p);
        QStringList okWarnings;
        const AppSettings okv = ok.withDefaults(&okWarnings);
        QVERIFY(okWarnings.isEmpty());
        QCOMPARE(okv.refreshSeconds, 30);
        QCOMPARE(okv.historyRetentionDays, 1);
        QCOMPARE(okv.warnThreshold, 1);
        QCOMPARE(okv.criticalThreshold, 100);
        QVERIFY(okv.exchangeRates.contains("USD"));
        QCOMPARE(okv.providers.first().refreshSeconds, 86400);
        QVERIFY(okv.validate());

        // Upper boundaries normalize with explicit warnings instead of silent rewriting.
        AppSettings bad;
        bad.refreshSeconds = 86401;
        bad.historyRetentionDays = 3651;
        bad.warnThreshold = 90;
        bad.highThreshold = 80;
        bad.criticalThreshold = 101;
        bad.language = "de";
        bad.exchangeRates.insert("EUR", -1.5);
        bad.exchangeRates.insert("GBP", 1.2);
        ProviderConfig bp;
        bp.id = "p2";
        bp.refreshSeconds = 10;
        bp.monthlyBudget = -5;
        bp.lowBalanceThreshold = -0.1;
        bad.providers.append(bp);
        QStringList warnings;
        const AppSettings v = bad.withDefaults(&warnings);
        QCOMPARE(v.refreshSeconds, 300);
        QCOMPARE(v.historyRetentionDays, 90);
        QCOMPARE(v.warnThreshold, 60);
        QCOMPARE(v.highThreshold, 80);
        QCOMPARE(v.criticalThreshold, 95);
        QCOMPARE(v.language, QString("en"));
        QVERIFY(!v.exchangeRates.contains("EUR"));
        QCOMPARE(v.exchangeRates.value("GBP"), 1.2);
        QCOMPARE(v.providers.first().refreshSeconds, 0.0);
        QCOMPARE(v.providers.first().monthlyBudget, 0.0);
        QCOMPARE(v.providers.first().lowBalanceThreshold, 0.0);
        QVERIFY(warnings.size() >= 8);
        QVERIFY(v.validate());

        // Boundary just below the lower limits.
        AppSettings low;
        low.refreshSeconds = 29;
        low.historyRetentionDays = 0;
        low.warnThreshold = 0;
        QStringList lowWarnings;
        const AppSettings lv = low.withDefaults(&lowWarnings);
        QCOMPARE(lv.refreshSeconds, 300);
        QCOMPARE(lv.historyRetentionDays, 90);
        QVERIFY(!lowWarnings.isEmpty());
        QVERIFY(lv.validate());

        // validate() rejects invalid settings and names the offending field.
        QString err;
        QVERIFY(!bad.validate(&err));
        QVERIFY(err.contains("refreshSeconds"));
        AppSettings negBudget;
        negBudget.providers.append(bp);
        negBudget.providers.first().refreshSeconds = 0;
        err.clear();
        QVERIFY(!negBudget.validate(&err));
        QVERIFY(err.contains("monthlyBudget"));
        AppSettings badRate;
        badRate.exchangeRates.insert("EUR", -1);
        err.clear();
        QVERIFY(!badRate.validate(&err));
        QVERIFY(err.contains("exchangeRates"));

        // Per-provider notification thresholds and manual subscription fields are validated too.
        AppSettings badNotif;
        ProviderConfig np;
        np.id = "p3";
        np.notifications.insert("warnPercent", 95);
        np.notifications.insert("criticalPercent", 80);
        badNotif.providers.append(np);
        err.clear();
        QVERIFY(!badNotif.validate(&err));
        QVERIFY(err.contains("notifications"));

        AppSettings badNotifRange;
        ProviderConfig nr;
        nr.id = "p4";
        nr.notifications.insert("budgetPercent", 150);
        badNotifRange.providers.append(nr);
        err.clear();
        QVERIFY(!badNotifRange.validate(&err));
        QVERIFY(err.contains("budgetPercent"));

        AppSettings badManual;
        ProviderConfig mp;
        mp.id = "p5";
        mp.manualSubscription.insert("price", -3.0);
        mp.manualSubscription.insert("renewsAt", "2026-12-01T00:00:00Z");
        mp.manualSubscription.insert("expiresAt", "2026-11-01T00:00:00Z");
        badManual.providers.append(mp);
        err.clear();
        QVERIFY(!badManual.validate(&err));
        QVERIFY(err.contains("price"));
        mp.manualSubscription.remove("price");
        badManual.providers[0] = mp;
        err.clear();
        QVERIFY(!badManual.validate(&err));
        QVERIFY(err.contains("expiresAt"));

        AppSettings badDate;
        ProviderConfig pd;
        pd.id = "p6";
        pd.manualSubscription.insert("renewsAt", "not-a-date");
        badDate.providers.append(pd);
        err.clear();
        QVERIFY(!badDate.validate(&err));
        QVERIFY(err.contains("renewsAt"));

        AppSettings goodManual;
        ProviderConfig gm;
        gm.id = "p7";
        gm.budgetCurrency = "usd";
        gm.notifications.insert("warnPercent", 70);
        gm.notifications.insert("criticalPercent", 90);
        gm.notifications.insert("budgetPercent", 80);
        gm.manualSubscription.insert("price", 12.5);
        gm.manualSubscription.insert("currency", "EUR");
        gm.manualSubscription.insert("renewsAt", "2026-12-01T00:00:00Z");
        gm.manualSubscription.insert("expiresAt", "2027-01-01T00:00:00Z");
        goodManual.providers.append(gm);
        QVERIFY(goodManual.validate(&err));
    }

    void manualSubscriptionCalendarDatesValidateAndRoundTrip()
    {
        // Date-only values are interpreted as a noon UTC calendar date.
        const QDateTime d = parseIso(QStringLiteral("2027-01-15"));
        QVERIFY(d.isValid());
        QCOMPARE(d.toUTC().toString(Qt::ISODate), QStringLiteral("2027-01-15T12:00:00Z"));
        QVERIFY(!parseIso(QStringLiteral("2027-02-30")).isValid());
        QVERIFY(!parseIso(QStringLiteral("2027-13-01")).isValid());

        AppSettings cfg;
        ProviderConfig p;
        p.id = QStringLiteral("p1");
        p.type = QStringLiteral("openai");
        p.name = QStringLiteral("Keys");
        p.manualSubscription = QJsonObject{
            {QStringLiteral("name"), QStringLiteral("Pro")},
            {QStringLiteral("price"), 19.99},
            {QStringLiteral("currency"), QStringLiteral("EUR")},
            {QStringLiteral("billingPeriod"), QStringLiteral("yearly")},
            {QStringLiteral("renewsAt"), QStringLiteral("2027-01-15T12:00:00Z")},
            {QStringLiteral("expiresAt"), QStringLiteral("2027-02-01T12:00:00Z")},
            {QStringLiteral("enabled"), true}
        };
        cfg.providers.append(p);
        QString err;
        QVERIFY2(cfg.validate(&err), qPrintable(err));
        const AppSettings reloaded = AppSettings::fromJson(cfg.toJson());
        QCOMPARE(reloaded.providers.size(), 1);
        const QJsonObject ms = reloaded.providers[0].manualSubscription;
        QCOMPARE(ms.value(QStringLiteral("renewsAt")).toString(), QStringLiteral("2027-01-15T12:00:00Z"));
        QCOMPARE(ms.value(QStringLiteral("expiresAt")).toString(), QStringLiteral("2027-02-01T12:00:00Z"));
        QCOMPARE(ms.value(QStringLiteral("price")).toDouble(), 19.99);
        QCOMPARE(ms.value(QStringLiteral("currency")).toString(), QStringLiteral("EUR"));

        // Date-only config values are accepted and normalised to noon UTC when parsed.
        AppSettings dateOnlyCfg;
        ProviderConfig p2 = p;
        p2.id = QStringLiteral("p2");
        p2.manualSubscription.insert(QStringLiteral("renewsAt"), QStringLiteral("2027-01-15"));
        p2.manualSubscription.remove(QStringLiteral("expiresAt"));
        dateOnlyCfg.providers.append(p2);
        QVERIFY2(dateOnlyCfg.validate(&err), qPrintable(err));
        const QDateTime parsed = parseIso(dateOnlyCfg.providers[0].manualSubscription.value(QStringLiteral("renewsAt")).toString());
        QCOMPARE(parsed.toUTC().date(), QDate(2027, 1, 15));
        QCOMPARE(parsed.toUTC().time(), QTime(12, 0));
    }

    void settingsStoreMissingFileReturnsDefaults()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + "/cfg/config.json";
        SettingsStore store(path);
        QStringList warnings;
        const SettingsLoadResult res = store.loadWithInfo();
        QVERIFY(res.error.isEmpty());
        QVERIFY(res.backupPath.isEmpty());
        QVERIFY(res.warnings.isEmpty());
        QVERIFY(!QFileInfo::exists(path));
        QCOMPARE(res.settings.refreshSeconds, 300);
        QCOMPARE(res.settings.warnThreshold, 60);
        QVERIFY(res.settings.providers.isEmpty());
        const AppSettings viaLoad = store.load(&warnings);
        QVERIFY(warnings.isEmpty());
        QCOMPARE(viaLoad.refreshSeconds, 300);
        // No stray backup files from a missing config.
        QCOMPARE(QDir(dir.path() + "/cfg").exists() ? QDir(dir.path() + "/cfg").entryList(QDir::Files).size() : 0, 0);
    }

    void settingsStoreCorruptJsonBacksUpAndReports()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + "/cfg/config.json";
        QVERIFY(QDir().mkpath(dir.path() + "/cfg"));
        const QByteArray raw = "{\"refreshSeconds\": 600, \"providers\": [ broken";
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(raw), qint64(raw.size()));
        }
        SettingsStore store(path);
        const SettingsLoadResult res = store.loadWithInfo();
        QVERIFY(!res.error.isEmpty());
        QVERIFY(res.error.contains("corrupt"));
        QVERIFY(!res.backupPath.isEmpty());
        QVERIFY(QFileInfo(res.backupPath).fileName().startsWith("config.json.corrupt-"));
        QCOMPARE(readAll(res.backupPath), raw);
        QCOMPARE(modeOf(res.backupPath), ownerOnlyFile());
        QCOMPARE(modeOf(dir.path() + "/cfg"), ownerOnlyDir());
        // Defaults are returned, the corrupt original is untouched and preserved.
        QCOMPARE(res.settings.refreshSeconds, 300);
        QCOMPARE(res.settings.warnThreshold, 60);
        QCOMPARE(readAll(path), raw);
        QVERIFY(QFile::exists(path));

        // Non-object JSON (valid JSON but not a config object) is treated as corrupt too.
        const QString arrayPath = dir.path() + "/cfg2/config.json";
        QVERIFY(QDir().mkpath(dir.path() + "/cfg2"));
        {
            QFile f(arrayPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("[]");
        }
        SettingsStore store2(arrayPath);
        const SettingsLoadResult res2 = store2.loadWithInfo();
        QVERIFY(!res2.error.isEmpty());
        QVERIFY(!res2.backupPath.isEmpty());
        QCOMPARE(readAll(res2.backupPath), QByteArray("[]"));
        QCOMPARE(modeOf(res2.backupPath), ownerOnlyFile());
    }

    void settingsStoreSaveIsPrivateAndAtomic()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString cfgDir = dir.path() + "/cfg";
        const QString path = cfgDir + "/config.json";
        SettingsStore store(path);

        AppSettings s;
        s.refreshSeconds = 600;
        s.warnThreshold = 50;
        s.highThreshold = 70;
        s.criticalThreshold = 90;
        s.exchangeRates.insert("EUR", 1.1);
        QString err;
        QVERIFY2(store.save(s, &err), qPrintable(err));
        QVERIFY(QFile::exists(path));
        QCOMPARE(modeOf(path), ownerOnlyFile());
        QCOMPARE(modeOf(cfgDir), ownerOnlyDir());
        QVERIFY(!QFile::exists(path + ".tmp"));
        const SettingsLoadResult loaded = store.loadWithInfo();
        QVERIFY(loaded.error.isEmpty());
        QVERIFY(loaded.warnings.isEmpty());
        QCOMPARE(loaded.settings.refreshSeconds, 600);
        QCOMPARE(loaded.settings.warnThreshold, 50);
        QCOMPARE(loaded.settings.exchangeRates.value("EUR"), 1.1);

        // Invalid settings are rejected and the existing valid file is not touched.
        AppSettings invalid = s;
        invalid.refreshSeconds = 5;
        err.clear();
        QVERIFY(!store.save(invalid, &err));
        QVERIFY(err.contains("refreshSeconds"));
        QCOMPARE(store.loadWithInfo().settings.refreshSeconds, 600);

        // Simulated I/O failure (read-only directory): the old config survives intact.
        const QByteArray before = readAll(path);
        QCOMPARE(QFile::setPermissions(cfgDir, QFileDevice::ReadOwner | QFileDevice::ExeOwner), true);
        AppSettings next = s;
        next.refreshSeconds = 900;
        err.clear();
        QVERIFY(!store.save(next, &err));
        QVERIFY(!err.isEmpty());
        QCOMPARE(QFile::setPermissions(cfgDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner), true);
        QCOMPARE(readAll(path), before);
        QCOMPARE(store.loadWithInfo().settings.refreshSeconds, 600);
        QVERIFY(!QFile::exists(path + ".tmp"));
    }

    void settingsStoreExistingLooseDirIsTightened()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString cfgDir = dir.path() + "/loose";
        QVERIFY(QDir().mkpath(cfgDir));
        QCOMPARE(QFile::setPermissions(cfgDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                                   | QFileDevice::ExeOwner | QFileDevice::ReadGroup
                                                   | QFileDevice::ExeGroup | QFileDevice::ReadOther
                                                   | QFileDevice::ExeOther), true);
        SettingsStore store(cfgDir + "/config.json");
        {
            QFile existing(cfgDir + "/config.json");
            QVERIFY(existing.open(QIODevice::WriteOnly));
            existing.write("{}");
        }
        QCOMPARE(QFile::setPermissions(cfgDir + "/config.json",
                                       QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                           | QFileDevice::ReadGroup | QFileDevice::ReadOther), true);
        QString err;
        QVERIFY2(store.save(AppSettings(), &err), qPrintable(err));
        QCOMPARE(modeOf(cfgDir), ownerOnlyDir());
        QCOMPARE(modeOf(cfgDir + "/config.json"), ownerOnlyFile());
    }
};

QTEST_MAIN(TestModel)
#include "test_model.moc"
