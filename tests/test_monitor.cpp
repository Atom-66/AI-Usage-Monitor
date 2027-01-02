#include "core/monitor.h"
#include "core/codexauth.h"
#include "core/i18n.h"
#include "providers/helpers.h"

#include <QDBusConnection>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>
#include <sys/stat.h>

using namespace aium;

namespace {
mode_t modeOf(const QString &path)
{
    struct stat st {};
    if (::stat(QFile::encodeName(path).constData(), &st) != 0)
        return 0;
    return st.st_mode & 0777;
}

const ProviderConfig *findProvider(const AppSettings &settings, const QString &id)
{
    for (const auto &p : settings.providers)
        if (p.id == id)
            return &p;
    return nullptr;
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

struct ScopedTestEnv {
    QTemporaryDir dir;
    QByteArray oldConfig;
    QByteArray oldData;
    QByteArray oldCache;
    ScopedTestEnv()
    {
        oldConfig = qgetenv("AIUM_CONFIG");
        oldData = qgetenv("AIUM_DATA_DIR");
        oldCache = qgetenv("AIUM_CACHE_DIR");
        qputenv("AIUM_CONFIG", (dir.path() + "/config.json").toUtf8());
        qputenv("AIUM_DATA_DIR", (dir.path() + "/data").toUtf8());
        qputenv("AIUM_CACHE_DIR", (dir.path() + "/cache").toUtf8());
    }
    ~ScopedTestEnv()
    {
        qputenv("AIUM_CONFIG", oldConfig);
        qputenv("AIUM_DATA_DIR", oldData);
        qputenv("AIUM_CACHE_DIR", oldCache);
    }
};

class MockNotificationSender : public NotificationSender {
public:
    bool result = true;
    int attempts = 0;
    QVector<NotificationEvent> sent;
    bool send(const NotificationEvent &event) override
    {
        ++attempts;
        sent.append(event);
        m_lastError = result ? QString() : QStringLiteral("mock: notification daemon unavailable");
        return result;
    }
};

QString testIdTokenStub()
{
    const QJsonObject header{{"alg", "none"}, {"typ", "JWT"}};
    const QJsonObject claims{
        {"email", "test@example.com"},
        {"https://api.openai.com/auth", QJsonObject{{"chatgpt_plan_type", "plus"},
                                                    {"chatgpt_account_id", "acct-test"}}},
    };
    auto b64 = [](const QJsonDocument &d) {
        return QString::fromLatin1(d.toJson(QJsonDocument::Compact)
                                       .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    };
    return b64(QJsonDocument(header)) + "." + b64(QJsonDocument(claims)) + ".sig";
}
} // namespace

class TestMonitor : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        qputenv("AIUM_CONFIG", (m_dir.path() + "/config.json").toUtf8());
        qputenv("AIUM_DATA_DIR", (m_dir.path() + "/data").toUtf8());
        qputenv("AIUM_CACHE_DIR", (m_dir.path() + "/cache").toUtf8());
        qputenv("AIUM_ALLOW_MEMORY_SECRETS", "1");
        // Keep tests independent of any host KWallet / secret-tool installation.
        QTemporaryDir emptyBin;
        qputenv("PATH", emptyBin.path().toUtf8());
        qputenv("DBUS_SESSION_BUS_ADDRESS", ("unix:path=" + emptyBin.filePath("no-bus")).toUtf8());
        QDBusConnection::disconnectFromBus("session");
    }

    void defaultsAndSnapshot()
    {
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        QCOMPARE(m.settings().providers.size(), 11);
        int enabled = 0;
        for (const auto &p : m.settings().providers)
            if (p.enabled) ++enabled;
        QCOMPARE(enabled, 5);
        QVERIFY(m.providerCount() == 5);
        const QJsonObject snap = m.snapshotPayload();
        QVERIFY(snap.contains("providerTypes"));
        QCOMPARE(snap.value("providers").toArray().size(), 5);
        QVERIFY(!snap.value("settings").toObject().contains("apiKey"));
    }

    void appletPayloadIsMinimalAndDeterministic()
    {
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        const QJsonObject payload = m.appletPayload();
        QVERIFY(!payload.contains("providerTypes"));
        QVERIFY(!payload.contains("subscriptions"));
        QVERIFY(!payload.contains("generatedAt"));
        QVERIFY(payload.contains("providers"));
        QVERIFY(payload.contains("lastSync"));
        const QJsonObject settings = payload.value("settings").toObject();
        QVERIFY(settings.contains("showRemaining"));
        QVERIFY(settings.contains("warnThreshold"));
        QVERIFY(settings.contains("highThreshold"));
        QVERIFY(settings.contains("criticalThreshold"));
        QVERIFY(!settings.contains("providers"));
        QCOMPARE(payload.value("language").toString(), QStringLiteral("en"));
        QCOMPARE(payload.value("providers").toArray().size(), 5);
        const QString compact = m.appletJsonString();
        QCOMPARE(compact, m.appletJsonString());
        QVERIFY(!compact.contains("\n"));
        QVERIFY(compact.size() < m.snapshotJsonString().size());
        const QJsonObject parsed = QJsonDocument::fromJson(compact.toUtf8()).object();
        QCOMPARE(parsed.value("providers").toArray().size(), 5);

        // The applet follows the application language setting, not Qt.locale().
        QJsonObject settingsJson = m.settings().toJson();
        settingsJson.insert("language", "pl");
        QVERIFY2(m.updateSettings(settingsJson, &err), qPrintable(err));
        const QJsonObject polish = m.appletPayload();
        QCOMPARE(polish.value("language").toString(), QStringLiteral("pl"));
        const QJsonObject parsedPolish = QJsonDocument::fromJson(m.appletJsonString().toUtf8()).object();
        QCOMPARE(parsedPolish.value("language").toString(), QStringLiteral("pl"));
    }

    void localizedTrayNotificationsAndBackendMessages()
    {
        // Tray menu labels come from the i18n catalog for the selected language.
        QCOMPARE(translationText(QStringLiteral("pl"), QStringLiteral("trayOpen")), QStringLiteral("Otwórz Monitor AI Usage"));
        QCOMPARE(translationText(QStringLiteral("pl"), QStringLiteral("trayRefreshAll")), QStringLiteral("Odśwież wszystkie"));
        QCOMPARE(translationText(QStringLiteral("pl"), QStringLiteral("trayQuit")), QStringLiteral("Zakończ"));
        QCOMPARE(translationText(QStringLiteral("en"), QStringLiteral("trayOpen")), QStringLiteral("Open AI Usage Monitor"));
        QCOMPARE(translationText(QStringLiteral("en"), QStringLiteral("trayRefreshAll")), QStringLiteral("Refresh all"));
        QCOMPARE(translationText(QStringLiteral("en"), QStringLiteral("trayQuit")), QStringLiteral("Quit"));

        // Limit names are localized through the shared i18n keys, including composite names.
        QCOMPARE(localizeLimitName(QStringLiteral("pl"), QStringLiteral("Weekly limit")), QStringLiteral("Limit tygodniowy"));
        QCOMPARE(localizeLimitName(QStringLiteral("pl"), QStringLiteral("Hourly limit")), QStringLiteral("Limit godzinowy"));
        QCOMPARE(localizeLimitName(QStringLiteral("pl"), QStringLiteral("Claude and GPT models — 5-hour limit")),
                 QStringLiteral("Modele Claude i GPT — limit 5-godzinny"));
        QCOMPARE(localizeLimitName(QStringLiteral("pl"), QStringLiteral("Gemini Models — Hourly limit")),
                 QStringLiteral("Modele Gemini — limit godzinowy"));
        QCOMPARE(localizeLimitName(QStringLiteral("pl"), QStringLiteral("unknown limit")), QStringLiteral("unknown limit"));
        QCOMPARE(localizeLimitName(QStringLiteral("en"), QStringLiteral("Weekly limit")), QStringLiteral("Weekly limit"));

        // Backend messages are matched against the msg* catalog and translated for PL.
        QCOMPARE(localizeMessage(QStringLiteral("pl"), QStringLiteral("OpenCode Go authorization failed. Sign in again.")),
                 QStringLiteral("Autoryzacja OpenCode Go nie powiodła się. Zaloguj się ponownie."));
        QCOMPARE(localizeMessage(QStringLiteral("pl"), QStringLiteral("limit exhausted")), QStringLiteral("limit wyczerpany"));
        QCOMPARE(localizeMessage(QStringLiteral("pl"),
                                 QStringLiteral("usage: OpenCode Go API key is not configured (set OPENCODE_GO_API_KEY, a key file, or store it in KWallet)")),
                 QStringLiteral("użycie: Klucz OpenCode Go API nie jest skonfigurowany (ustaw OPENCODE_GO_API_KEY, plik z kluczem lub zapisz go w KWallet)"));
        QCOMPARE(localizeMessage(QStringLiteral("pl"), QStringLiteral("usage: API key not configured")),
                 QStringLiteral("użycie: klucz API nie jest skonfigurowany"));
        QCOMPARE(localizeMessage(QStringLiteral("pl"), QStringLiteral("unmapped backend message")),
                 QStringLiteral("unmapped backend message"));
        QCOMPARE(localizeMessage(QStringLiteral("en"), QStringLiteral("limit exhausted")), QStringLiteral("limit exhausted"));

        // Snapshot payload localization covers visible backend fields but leaves raw identifiers.
        const QJsonObject payload{
            {"conversionNote", "Totals are kept per currency; configure exchange rates to convert"},
            {"providerTypes", QJsonObject{{"opencode-go",
                                           QJsonObject{{"type", "opencode-go"}, {"name", "OpenCode Go"},
                                                       {"description", "Go subscription windows from the official usage endpoint + local OpenCode session statistics."},
                                                       {"authHint", "Existing OpenCode CLI login, OPENCODE_GO_API_KEY or a key file"}}}}},
            {"providers", QJsonArray{QJsonObject{
                {"id", "opencode-go"}, {"type", "opencode-go"}, {"name", "OpenCode Go"},
                {"error", "OpenCode Go authorization failed. Sign in again."},
                {"source", "Go usage API + local OpenCode statistics"},
                {"details", QJsonArray{"API key usage: $10.00 total, $1.00 today, $2.00 this week, $3.00 this month"}},
                {"unavailable", QJsonArray{"usage: OpenCode Go API key is not configured (set OPENCODE_GO_API_KEY, a key file, or store it in KWallet)"}},
                {"limits", QJsonArray{QJsonObject{{"id", "rolling"}, {"name", "Weekly limit"}, {"note", "limit exhausted"}}}},
                {"subscription", QJsonObject{{"source", "auto"}, {"note", "Price and renewal date are not exposed by the Claude usage API"}}},
            }}},
            {"subscriptions", QJsonObject{
                {"conversionNote", "Totals are kept per currency; configure exchange rates to convert"},
                {"convertedUSD", QJsonValue::Null},
            }},
        };
        const QJsonObject plPayload = localizeSnapshotPayload(payload, QStringLiteral("pl"));
        QCOMPARE(plPayload.value("conversionNote").toString(),
                 QStringLiteral("Sumy są przechowywane osobno dla każdej waluty; skonfiguruj kursy walut, aby je przeliczyć"));
        const QJsonObject plMeta = plPayload.value("providerTypes").toObject().value("opencode-go").toObject();
        QCOMPARE(plMeta.value("type").toString(), QStringLiteral("opencode-go"));
        QCOMPARE(plMeta.value("name").toString(), QStringLiteral("OpenCode Go"));
        QCOMPARE(plMeta.value("description").toString(),
                 QStringLiteral("Okna subskrypcji Go z oficjalnego endpointu użycia + lokalne statystyki sesji OpenCode."));
        QCOMPARE(plMeta.value("authHint").toString(),
                 QStringLiteral("Istniejące logowanie OpenCode CLI, OPENCODE_GO_API_KEY lub plik z kluczem"));
        const QJsonObject plProvider = plPayload.value("providers").toArray().at(0).toObject();
        QCOMPARE(plProvider.value("id").toString(), QStringLiteral("opencode-go"));
        QCOMPARE(plProvider.value("type").toString(), QStringLiteral("opencode-go"));
        QCOMPARE(plProvider.value("error").toString(), QStringLiteral("Autoryzacja OpenCode Go nie powiodła się. Zaloguj się ponownie."));
        QCOMPARE(plProvider.value("source").toString(), QStringLiteral("API użycia Go + lokalne statystyki OpenCode"));
        QCOMPARE(plProvider.value("details").toArray().at(0).toString(),
                 QStringLiteral("Użycie klucza API: łącznie $10.00, dziś $1.00, w tym tygodniu $2.00, w tym miesiącu $3.00"));
        QCOMPARE(plProvider.value("unavailable").toArray().at(0).toString(),
                 QStringLiteral("użycie: Klucz OpenCode Go API nie jest skonfigurowany (ustaw OPENCODE_GO_API_KEY, plik z kluczem lub zapisz go w KWallet)"));
        const QJsonObject plLimit = plProvider.value("limits").toArray().at(0).toObject();
        QCOMPARE(plLimit.value("id").toString(), QStringLiteral("rolling"));
        QCOMPARE(plLimit.value("name").toString(), QStringLiteral("Limit tygodniowy"));
        QCOMPARE(plLimit.value("note").toString(), QStringLiteral("limit wyczerpany"));
        const QJsonObject plSub = plProvider.value("subscription").toObject();
        QCOMPARE(plSub.value("source").toString(), QStringLiteral("auto"));
        QCOMPARE(plSub.value("note").toString(), QStringLiteral("Cena i data odnowienia nie są udostępniane przez API użycia Claude"));
        QCOMPARE(plPayload.value("subscriptions").toObject().value("conversionNote").toString(),
                 QStringLiteral("Sumy są przechowywane osobno dla każdej waluty; skonfiguruj kursy walut, aby je przeliczyć"));
        QCOMPARE(localizeSnapshotPayload(payload, QStringLiteral("en")), payload);

        // Monitor emits the localized payload for the configured language (EN stays default).
        ScopedTestEnv env;
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        QJsonObject settingsJson = m.settings().toJson();
        settingsJson.insert("language", "pl");
        QVERIFY2(m.updateSettings(settingsJson, &err), qPrintable(err));
        const QJsonObject snap = m.snapshotPayload();
        QCOMPARE(snap.value("settings").toObject().value("language").toString(), QStringLiteral("pl"));
        QCOMPARE(snap.value("subscriptions").toObject().value("conversionNote").toString(),
                 QStringLiteral("Sumy są przechowywane osobno dla każdej waluty; skonfiguruj kursy walut, aby je przeliczyć"));
        QCOMPARE(snap.value("providerTypes").toObject().value("opencode-go").toObject().value("description").toString(),
                 QStringLiteral("Okna subskrypcji Go z oficjalnego endpointu użycia + lokalne statystyki sesji OpenCode."));
        QCOMPARE(m.appletPayload().value("language").toString(), QStringLiteral("pl"));

        // Notifications also translate limit names inside the localized body.
        ProviderSnapshot provider;
        provider.id = QStringLiteral("codex");
        provider.type = QStringLiteral("codex");
        provider.name = QStringLiteral("ChatGPT");
        provider.authStatus = QStringLiteral("authorized");
        provider.connection = QStringLiteral("online");
        provider.limits.append(percentLimit(QStringLiteral("weekly"), QStringLiteral("Weekly limit"),
                                            QStringLiteral("subscription"), QStringLiteral("weekly"), 85, {}, QStringLiteral("live")));
        ProviderConfig cfg;
        cfg.id = provider.id;
        cfg.type = provider.type;
        AppSettings notifSettings;
        notifSettings.notificationsEnabled = true;
        notifSettings.language = QStringLiteral("pl");
        NotificationEngine engine(nullptr);
        const QVector<NotificationEvent> events = engine.evaluate(provider, cfg, notifSettings, nullptr);
        QVERIFY(!events.isEmpty());
        QVERIFY2(events.first().body.contains(QStringLiteral("Limit tygodniowy: wykorzystano 85%")), qPrintable(events.first().body));
        QCOMPARE(events.first().title, QStringLiteral("ChatGPT: 85%"));

        notifSettings.language = QStringLiteral("en");
        NotificationEngine enEngine(nullptr);
        const QVector<NotificationEvent> enEvents = enEngine.evaluate(provider, cfg, notifSettings, nullptr);
        QVERIFY(!enEvents.isEmpty());
        QVERIFY2(enEvents.first().body.contains(QStringLiteral("Weekly limit is at 85%")), qPrintable(enEvents.first().body));
    }

    void policyAndNotifications()
    {
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        QJsonObject sjson = m.settings().toJson();
        QJsonArray providers = sjson.value("providers").toArray();
        for (int i = 0; i < providers.size(); ++i) {
            QJsonObject p = providers[i].toObject();
            if (p.value("id").toString() == "opencode-go") {
                p.insert("hiddenLimits", QJsonArray{"opencode-weekly"});
                p.insert("manualSubscription", QJsonObject{
                    {"enabled", true}, {"name", "Go"}, {"price", 10.0}, {"currency", "USD"},
                    {"billingPeriod", "monthly"}, {"renewsAt", "2026-12-31T00:00:00Z"},
                    {"status", "active"}});
                p.insert("monthlyBudget", 20.0);
                p.insert("budgetCurrency", "USD");
            }
            providers[i] = p;
        }
        sjson.insert("providers", providers);
        QVERIFY(m.updateSettings(sjson, &err));

        QSignalSpy spy(&m, &Monitor::notification);
        MockNotificationSender sender;
        m.setNotificationSender(&sender);
        ProviderSnapshot snap;
        snap.id = "opencode-go";
        snap.type = "opencode-go";
        snap.name = "OpenCode Go";
        snap.connection = "online";
        snap.authStatus = "authorized";
        snap.confidence = "live";
        snap.updatedAt = QDateTime::currentDateTimeUtc();
        snap.limits.append(percentLimit("opencode-rolling", "5-hour limit", "subscription", "rolling", 17,
                                        QDateTime::currentDateTimeUtc().addSecs(3600), "live"));
        snap.limits.append(percentLimit("opencode-weekly", "Weekly limit", "subscription", "weekly", 50,
                                        QDateTime::currentDateTimeUtc().addSecs(86400), "live"));
        snap.hasCosts = true;
        snap.costMonth = 5.0;
        snap.costCurrency = "USD";
        m.handleSnapshotForTest(snap);

        const QJsonObject payload = m.snapshotPayload();
        QJsonObject found;
        for (const auto &v : payload.value("providers").toArray()) {
            if (v.toObject().value("id").toString() == "opencode-go")
                found = v.toObject();
        }
        QVERIFY(!found.isEmpty());
        const QJsonObject sub = found.value("subscription").toObject();
        QCOMPARE(sub.value("source").toString(), QString("manual"));
        QVERIFY(sub.value("hasPrice").toBool());
        QCOMPARE(sub.value("price").toDouble(), 10.0);
        QCOMPARE(sub.value("renewsAt").toString(), QString("2026-12-31T00:00:00Z"));

        bool sawHidden = false, sawBudget = false;
        for (const auto &lv : found.value("limits").toArray()) {
            const QJsonObject l = lv.toObject();
            if (l.value("id").toString() == "opencode-weekly")
                sawHidden = l.value("hidden").toBool();
            if (l.value("id").toString() == "budget-monthly") {
                sawBudget = true;
                QCOMPARE(l.value("scope").toString(), QString("budget"));
                QCOMPARE(l.value("percent").toDouble(), 25.0);
                QCOMPARE(l.value("source").toString(), QString("manual"));
            }
        }
        QVERIFY(sawHidden);
        QVERIFY(sawBudget);

        // 85% crossing emits one threshold notification, repeat does not duplicate.
        snap.limits[0] = percentLimit("opencode-rolling", "5-hour limit", "subscription", "rolling", 85,
                                      QDateTime::currentDateTimeUtc().addSecs(3600), "live");
        m.handleSnapshotForTest(snap);
        const int firstCount = spy.count();
        QVERIFY(firstCount >= 1);
        m.handleSnapshotForTest(snap);
        QCOMPARE(spy.count(), firstCount);
    }

    void notificationSendFailureRetriesUntilConfirmed()
    {
        ScopedTestEnv env;
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        QJsonObject sjson = m.settings().toJson();
        sjson.insert("language", "pl");
        QVERIFY(m.updateSettings(sjson, &err));
        MockNotificationSender sender;
        sender.result = false;
        m.setNotificationSender(&sender);
        QSignalSpy spy(&m, &Monitor::notification);

        ProviderSnapshot snap;
        snap.id = "opencode-go";
        snap.type = "opencode-go";
        snap.name = "OpenCode Go";
        snap.connection = "online";
        snap.authStatus = "authorized";
        snap.confidence = "live";
        snap.updatedAt = QDateTime::currentDateTimeUtc();
        snap.limits.append(percentLimit("opencode-rolling", "5-hour limit", "subscription", "rolling", 85,
                                        QDateTime::currentDateTimeUtc().addSecs(3600), "live"));

        // Delivery fails (e.g. no notification daemon): no dedupe entry is written.
        m.handleSnapshotForTest(snap);
        QCOMPARE(sender.attempts, 1);
        QCOMPARE(spy.count(), 1);
        const QString key = spy.at(0).at(2).toString();
        QVERIFY(!key.isEmpty());
        QVERIFY(!m.historyStore()->wasNotificationSent(key));
        QCOMPARE(m.notificationFailureCount(), 1);
        QVERIFY2(sender.sent.last().body.contains("wykorzystano 85%"), qPrintable(sender.sent.last().body));

        // The next evaluation retries the same alert instead of losing it permanently.
        m.handleSnapshotForTest(snap);
        QCOMPARE(sender.attempts, 2);
        QCOMPARE(spy.count(), 2);
        QVERIFY(!m.historyStore()->wasNotificationSent(key));
        QCOMPARE(m.notificationFailureCount(), 2);

        // Once the send succeeds the dedupe entry is recorded and no duplicate follows.
        sender.result = true;
        m.handleSnapshotForTest(snap);
        QCOMPARE(sender.attempts, 3);
        QCOMPARE(spy.count(), 3);
        QVERIFY(m.historyStore()->wasNotificationSent(key));
        QCOMPARE(m.notificationFailureCount(), 2);
        m.handleSnapshotForTest(snap);
        QCOMPARE(sender.attempts, 3);
        QCOMPARE(spy.count(), 3);
    }

    void notificationSenderWithoutDaemonKeepsRetryable()
    {
        // The real NotificationSender must report failure when no notification daemon is
        // registered (the suite runs with a private nonexistent session bus).
        NotificationSender realSender;
        NotificationEvent event;
        event.key = QStringLiteral("threshold:p1:l1:0");
        event.providerId = QStringLiteral("p1");
        event.kind = QStringLiteral("threshold");
        event.title = QStringLiteral("title");
        event.body = QStringLiteral("body");
        QVERIFY(!realSender.send(event));
        QVERIFY2(realSender.lastError().contains("not running"), qPrintable(realSender.lastError()));

        // A D-Bus outage must not consume the dedupe entry: the alert is retried on the
        // next evaluation and is never silently lost.
        ScopedTestEnv env;
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        QSignalSpy spy(&m, &Monitor::notification);

        ProviderSnapshot snap;
        snap.id = QStringLiteral("opencode-go");
        snap.type = QStringLiteral("opencode-go");
        snap.name = QStringLiteral("OpenCode Go");
        snap.connection = QStringLiteral("online");
        snap.authStatus = QStringLiteral("authorized");
        snap.confidence = QStringLiteral("live");
        snap.updatedAt = QDateTime::currentDateTimeUtc();
        snap.limits.append(percentLimit(QStringLiteral("opencode-rolling"), QStringLiteral("5-hour limit"),
                                        QStringLiteral("subscription"), QStringLiteral("rolling"), 86,
                                        QDateTime::currentDateTimeUtc().addSecs(3600), QStringLiteral("live")));

        m.handleSnapshotForTest(snap);
        QCOMPARE(spy.count(), 1);
        const QString key = spy.at(0).at(2).toString();
        QVERIFY(!key.isEmpty());
        QVERIFY(!m.historyStore()->wasNotificationSent(key));
        QCOMPARE(m.notificationFailureCount(), 1);

        m.handleSnapshotForTest(snap);
        QCOMPARE(spy.count(), 2);
        QVERIFY(!m.historyStore()->wasNotificationSent(key));
        QCOMPARE(m.notificationFailureCount(), 2);
    }

    void secretStoreRemoveClearsMemoryCache()
    {
        ScopedTestEnv env;
        SecretStore store;
        QString err;
        QVERIFY2(store.set(QStringLiteral("refresh-key"), QStringLiteral("token-value"), &err), qPrintable(err));
        QCOMPARE(store.get(QStringLiteral("refresh-key")), QStringLiteral("token-value"));

        // Removing must drop the in-memory copy too, so a subsequent get cannot
        // resurrect the cleared secret after the OAuth refresh was revoked.
        QVERIFY2(store.remove(QStringLiteral("refresh-key"), &err), qPrintable(err));
        QVERIFY(store.get(QStringLiteral("refresh-key")).isEmpty());
        QVERIFY2(store.remove(QStringLiteral("refresh-key"), &err), qPrintable(err));

        err.clear();
        QVERIFY(!store.remove(QString(), &err));
        QVERIFY(err.contains(QStringLiteral("empty")));
    }

    void subscriptionsTotalsStayPerCurrency()
    {
        Monitor m;
        QString err;
        m.initialize(&err);
        QJsonObject sjson = m.settings().toJson();
        QJsonArray providers = sjson.value("providers").toArray();
        for (int i = 0; i < providers.size(); ++i) {
            QJsonObject p = providers[i].toObject();
            if (p.value("id").toString() == "opencode-go") {
                p.insert("manualSubscription", QJsonObject{{"enabled", true}, {"name", "Go"}, {"price", 10.0}, {"currency", "USD"}, {"billingPeriod", "monthly"}});
            }
            if (p.value("id").toString() == "antigravity") {
                p.insert("manualSubscription", QJsonObject{{"enabled", true}, {"name", "Antigravity"}, {"price", 12.0}, {"currency", "EUR"}, {"billingPeriod", "yearly"}});
            }
            providers[i] = p;
        }
        sjson.insert("providers", providers);
        m.updateSettings(sjson);

        ProviderSnapshot a;
        a.id = "opencode-go"; a.type = "opencode-go"; a.name = "OpenCode Go";
        a.configured = true;
        a.updatedAt = QDateTime::currentDateTimeUtc();
        m.handleSnapshotForTest(a);
        ProviderSnapshot b;
        b.id = "antigravity"; b.type = "antigravity"; b.name = "Google Antigravity";
        b.configured = true;
        b.updatedAt = QDateTime::currentDateTimeUtc();
        m.handleSnapshotForTest(b);

        const QJsonObject subs = m.subscriptionsView();
        QCOMPARE(subs.value("totalsByCurrency").toArray().size(), 2);
        QVERIFY(subs.value("convertedUSD").isNull());
        QJsonObject s2 = m.settings().toJson();
        s2.insert("exchangeRates", QJsonObject{{"EUR", 1.25}});
        m.updateSettings(s2);
        const QJsonObject subs2 = m.subscriptionsView();
        QVERIFY(subs2.value("convertedUSD").isObject());
        QCOMPARE(subs2.value("convertedUSD").toObject().value("monthly").toDouble(), 10.0 + 12.0 / 12.0 * 1.25);
    }

    void subscriptionsSkipUnconfigured()
    {
        Monitor m;
        QString err;
        m.initialize(&err);
        QJsonObject sjson = m.settings().toJson();
        QJsonArray providers = sjson.value("providers").toArray();
        for (int i = 0; i < providers.size(); ++i) {
            QJsonObject p = providers[i].toObject();
            p.insert("enabled", p.value("id").toString() == "openrouter");
            p.insert("manualSubscription", QJsonObject{});
            providers[i] = p;
        }
        sjson.insert("providers", providers);
        m.updateSettings(sjson);
        ProviderSnapshot unconfigured;
        unconfigured.id = "openrouter"; unconfigured.type = "openrouter"; unconfigured.name = "OpenRouter";
        unconfigured.authStatus = "missing_key";
        unconfigured.connection = "not_configured";
        unconfigured.confidence = "unavailable";
        unconfigured.configured = false;
        unconfigured.updatedAt = QDateTime::currentDateTimeUtc();
        m.handleSnapshotForTest(unconfigured);
        const QJsonObject subs = m.subscriptionsView();
        QVERIFY(subs.value("entries").toArray().isEmpty());
        QVERIFY(subs.value("totalsByCurrency").toArray().isEmpty());
    }

    void backoffGrowsAndCaps()
    {
        QCOMPARE(Monitor::backoffSeconds(300, 1), 300);
        QCOMPARE(Monitor::backoffSeconds(300, 2), 600);
        QCOMPARE(Monitor::backoffSeconds(300, 3), 1200);
        QCOMPARE(Monitor::backoffSeconds(300, 4), 1800);
        QCOMPARE(Monitor::backoffSeconds(30, 1), 30);
        QCOMPARE(Monitor::backoffSeconds(30, 10), 1800);
        // Minimum 30 s is preserved even for smaller inputs.
        QCOMPARE(Monitor::backoffSeconds(5, 1), 30);
        QCOMPARE(Monitor::backoffSeconds(5, 2), 60);
    }

    void degradedErrorsBackOffAndHonourRetryAfter()
    {
        ScopedTestEnv env;
        QVERIFY(env.dir.isValid());
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        auto clock = std::make_shared<qint64>(1000000);
        m.setNowProvider([clock]() { return *clock; });
        const QString id = QStringLiteral("opencode-go");
        auto online = [&]() {
            ProviderSnapshot s;
            s.id = id;
            s.type = id;
            s.name = QStringLiteral("OpenCode Go");
            s.connection = QStringLiteral("online");
            s.authStatus = QStringLiteral("authorized");
            s.confidence = QStringLiteral("live");
            s.updatedAt = QDateTime::currentDateTimeUtc();
            return s;
        };
        auto degraded = [&](const QString &error, int retryAfter = 0) {
            ProviderSnapshot s = online();
            s.connection = QStringLiteral("degraded");
            s.error = error;
            s.retryAfterSeconds = retryAfter;
            return s;
        };

        m.handleSnapshotForTest(online());
        QCOMPARE(m.errorCountForTest(id), 0);
        QCOMPARE(m.nextDueForTest(id), *clock + 300);

        // Degraded with an HTTP 429 error must count as a failure and back off (2x, cap 1800).
        *clock += 10;
        m.handleSnapshotForTest(degraded(QStringLiteral("Claude usage API is rate-limited (HTTP 429); retry later")));
        QCOMPARE(m.errorCountForTest(id), 1);
        QCOMPARE(m.nextDueForTest(id), *clock + 300);
        *clock += 10;
        m.handleSnapshotForTest(degraded(QStringLiteral("Claude usage access was forbidden (HTTP 403); check subscription entitlement")));
        QCOMPARE(m.errorCountForTest(id), 2);
        QCOMPARE(m.nextDueForTest(id), *clock + 600);
        *clock += 10;
        m.handleSnapshotForTest(degraded(QStringLiteral("ChatGPT/Codex usage API is rate-limited (HTTP 429); retry later")));
        QCOMPARE(m.errorCountForTest(id), 3);
        QCOMPARE(m.nextDueForTest(id), *clock + 1200);
        *clock += 10;
        m.handleSnapshotForTest(degraded(QStringLiteral("removed request (HTTP 429)")));
        QCOMPARE(m.errorCountForTest(id), 4);
        QCOMPARE(m.nextDueForTest(id), *clock + 1800);
        *clock += 10;
        m.handleSnapshotForTest(degraded(QStringLiteral("removed request (HTTP 429)")));
        QCOMPARE(m.errorCountForTest(id), 5);
        QCOMPARE(m.nextDueForTest(id), *clock + 1800); // cap

        // A real success resets the failure counter and returns to the normal interval.
        *clock += 10;
        m.handleSnapshotForTest(online());
        QCOMPARE(m.errorCountForTest(id), 0);
        QCOMPARE(m.nextDueForTest(id), *clock + 300);

        // Retry-After overrides the backoff only when it is larger; smaller values are ignored.
        *clock += 10;
        m.handleSnapshotForTest(degraded(QStringLiteral("rate-limited (HTTP 429); retry later"), 900));
        QCOMPARE(m.errorCountForTest(id), 1);
        QCOMPARE(m.nextDueForTest(id), *clock + 900);
        *clock += 10;
        m.handleSnapshotForTest(degraded(QStringLiteral("rate-limited (HTTP 429); retry later"), 60));
        QCOMPARE(m.errorCountForTest(id), 2);
        QCOMPARE(m.nextDueForTest(id), *clock + 600);

        // Degraded without an error is a success and resets the counter.
        *clock += 10;
        ProviderSnapshot degradedNoError = degraded(QString());
        m.handleSnapshotForTest(degradedNoError);
        QCOMPARE(m.errorCountForTest(id), 0);
        QCOMPARE(m.nextDueForTest(id), *clock + 300);
    }

    void updateSettingsPreservesScheduleForUnchangedProviders()
    {
        ScopedTestEnv env;
        QVERIFY(env.dir.isValid());
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        auto clock = std::make_shared<qint64>(1000000);
        m.setNowProvider([clock]() { return *clock; });
        const QString id = QStringLiteral("opencode-go");
        auto snapshot = [&](const QString &connection, const QString &error) {
            ProviderSnapshot s;
            s.id = id;
            s.type = id;
            s.name = QStringLiteral("OpenCode Go");
            s.connection = connection;
            s.error = error;
            s.authStatus = QStringLiteral("authorized");
            s.confidence = QStringLiteral("live");
            s.updatedAt = QDateTime::currentDateTimeUtc();
            return s;
        };

        m.handleSnapshotForTest(snapshot(QStringLiteral("online"), QString()));
        *clock += 1000;
        m.handleSnapshotForTest(snapshot(QStringLiteral("degraded"),
                                         QStringLiteral("Claude usage API is rate-limited (HTTP 429); retry later")));
        m.handleSnapshotForTest(snapshot(QStringLiteral("degraded"),
                                         QStringLiteral("Claude usage API is rate-limited (HTTP 429); retry later")));
        const qint64 dueBefore = m.nextDueForTest(id);
        QCOMPARE(m.errorCountForTest(id), 2);
        QCOMPARE(dueBefore, *clock + 600);

        // Changing an unrelated setting (theme) must not reset backoff or schedule a fetch.
        QJsonObject s = m.settings().toJson();
        s.insert(QStringLiteral("theme"), QStringLiteral("dark"));
        QVERIFY2(m.updateSettings(s, &err), qPrintable(err));
        QCOMPARE(m.nextDueForTest(id), dueBefore);
        QCOMPARE(m.errorCountForTest(id), 2);
        QVERIFY(!m.isBusy());
        QSignalSpy changedSpy(&m, &Monitor::snapshotChanged);
        m.tickForTest();
        QCOMPARE(changedSpy.count(), 0);
        QVERIFY(!m.isBusy()); // no provider fetch was started by the settings save

        // Changing the provider configuration itself still reloads and resets the schedule.
        QJsonObject s2 = m.settings().toJson();
        QJsonArray providers = s2.value(QStringLiteral("providers")).toArray();
        for (int i = 0; i < providers.size(); ++i) {
            QJsonObject p = providers[i].toObject();
            if (p.value(QStringLiteral("id")).toString() == id)
                p.insert(QStringLiteral("refreshSeconds"), 120);
            providers[i] = p;
        }
        s2.insert(QStringLiteral("providers"), providers);
        QVERIFY2(m.updateSettings(s2, &err), qPrintable(err));
        QCOMPARE(m.errorCountForTest(id), 0);
        QVERIFY(m.nextDueForTest(id) != dueBefore);

        // Enabling a new provider still reloads the provider set.
        QJsonObject s3 = m.settings().toJson();
        providers = s3.value(QStringLiteral("providers")).toArray();
        for (int i = 0; i < providers.size(); ++i) {
            QJsonObject p = providers[i].toObject();
            if (p.value(QStringLiteral("id")).toString() == QStringLiteral("codex"))
                p.insert(QStringLiteral("enabled"), true);
            providers[i] = p;
        }
        s3.insert(QStringLiteral("providers"), providers);
        QVERIFY2(m.updateSettings(s3, &err), qPrintable(err));
        QCOMPARE(m.providerCount(), 6);
    }

    void codexAuthLifecycle()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        QJsonObject settings = m.settings().toJson();
        QJsonArray providers = settings.value("providers").toArray();
        const QString authFile = dir.path() + "/cli-auth.json";
        for (int i = 0; i < providers.size(); ++i) {
            QJsonObject p = providers[i].toObject();
            if (p.value("id").toString() == "codex") {
                p.insert("options", QJsonObject{
                                       {"codexAuthSource", "auto"},
                                       {"authFile", authFile},
                                       {"usageUrl", "http://127.0.0.1:9/usage"},
                                       {"tokenUrl", "http://127.0.0.1:9/token"},
                                       {"sessionsDir", dir.path() + "/sessions"},
                                   });
            }
            providers[i] = p;
        }
        settings.insert("providers", providers);
        QVERIFY(m.updateSettings(settings, &err));

        const QString idToken = testIdTokenStub();
        const QJsonObject doc = CodexAuth::makeAuthDocument("fake-access-token", "fake-refresh-token", idToken);
        const QString compact = QString::fromUtf8(QJsonDocument(doc).toJson(QJsonDocument::Compact));
        QCOMPARE(m.setCodexAuth("codex", compact, &err), QString("stored"));
        const ProviderConfig *cfg = findProvider(m.settings(), "codex");
        QVERIFY(cfg != nullptr);
        QVERIFY(cfg->enabled);
        QCOMPARE(cfg->options.value("codexAuthSource").toString(), QString("app"));
        QVERIFY(m.secretStore()->get(cfg->secretKey).contains("fake-refresh-token"));
        const QString snap = m.snapshotJsonString();
        QVERIFY(!snap.contains("fake-access-token"));
        QVERIFY(!snap.contains("fake-refresh-token"));

        QVERIFY(m.disconnectProvider("codex", &err));
        cfg = findProvider(m.settings(), "codex");
        QVERIFY(cfg != nullptr);
        QVERIFY(!cfg->enabled);
        QCOMPARE(cfg->options.value("codexAuthSource").toString(), QString("none"));
        QVERIFY(m.secretStore()->get(cfg->secretKey).isEmpty());

        // Existing Codex CLI session can be adopted without copying rotating refresh tokens.
        QJsonObject cliDoc = CodexAuth::makeAuthDocument("cli-access", "cli-refresh", idToken);
        QVERIFY(CodexAuth::writeAuthFileAtomic(authFile, cliDoc, &err));
        const QString adopted = m.useExistingAuth("codex", &err);
        QVERIFY2(!adopted.isEmpty(), qPrintable(err));
        cfg = findProvider(m.settings(), "codex");
        QVERIFY(cfg != nullptr);
        QVERIFY(cfg->enabled);
        QCOMPARE(cfg->options.value("codexAuthSource").toString(), QString("cli"));
        QVERIFY(m.secretStore()->get(cfg->secretKey).isEmpty());
        QTest::qWait(50);
    }

    void secretsNeverInSnapshotOrDiagnostics()
    {
        Monitor m;
        QString err;
        m.initialize(&err);
        const QString res = m.setProviderSecret("opencode-go", "super-secret-test-key");
        QCOMPARE(res, QString("stored"));
        const QString snap = m.snapshotJsonString();
        QVERIFY(!snap.contains("super-secret-test-key"));
        const QString diag = QString::fromUtf8(QJsonDocument(m.diagnostics()).toJson());
        QVERIFY(!diag.contains("super-secret-test-key"));
        QVERIFY(diag.contains("secretBackend"));
    }

    void clearSecretUpdatesSnapshotImmediately()
    {
        ScopedTestEnv env;
        EnvVar envKey("OPENROUTER_API_KEY");
        qunsetenv("OPENROUTER_API_KEY");
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));

        QCOMPARE(m.setProviderSecret("openrouter", "sk-or-test-clear"), QString("stored"));
        QJsonObject seed;
        seed.insert("id", "openrouter");
        seed.insert("type", "openrouter");
        seed.insert("name", "OpenRouter");
        seed.insert("authStatus", "authorized");
        seed.insert("connection", "online");
        seed.insert("confidence", "live");
        seed.insert("updatedAt", QDateTime::currentDateTimeUtc().toUTC().toString(Qt::ISODate));
        m.handleSnapshotForTest(ProviderSnapshot::fromJson(seed));

        auto providerJson = [&m](const QString &id) {
            for (const auto &v : m.snapshotPayload().value("providers").toArray()) {
                if (v.toObject().value("id").toString() == id)
                    return v.toObject();
            }
            return QJsonObject();
        };
        QJsonObject before = providerJson("openrouter");
        QCOMPARE(before.value("authStatus").toString(), QString("authorized"));
        QCOMPARE(before.value("connection").toString(), QString("online"));
        QCOMPARE(before.value("configured").toBool(), true);

        QSignalSpy spy(&m, &Monitor::snapshotChanged);
        err.clear();
        QVERIFY2(m.removeProviderSecret("openrouter", &err), qPrintable(err));
        QVERIFY(err.isEmpty());
        QVERIFY(spy.count() >= 1);
        QVERIFY(m.secretStore()->get("openrouter-api-key").isEmpty());

        const QJsonObject after = providerJson("openrouter");
        QCOMPARE(after.value("authStatus").toString(), QString("missing_key"));
        QCOMPARE(after.value("connection").toString(), QString("not_configured"));
        QCOMPARE(after.value("configured").toBool(), false);
        QCOMPARE(after.value("confidence").toString(), QString("unavailable"));
        QVERIFY(!after.value("error").toString().isEmpty());
        QString unavailableText;
        for (const auto &u : after.value("unavailable").toArray())
            unavailableText += u.toString() + " ";
        QVERIFY(unavailableText.contains("API key not configured"));

        // The persisted cache used by the CLI/applet reflects the cleared state too.
        const QJsonObject cached = m.historyStore()->loadSnapshotCache();
        QJsonObject cachedProv;
        for (const auto &v : cached.value("providers").toArray()) {
            if (v.toObject().value("id").toString() == "openrouter")
                cachedProv = v.toObject();
        }
        QCOMPARE(cachedProv.value("authStatus").toString(), QString("missing_key"));

        // Unknown providers surface an explicit error for the UI.
        err.clear();
        QVERIFY(!m.removeProviderSecret("does-not-exist", &err));
        QVERIFY(!err.isEmpty());
    }

    void addAndRemoveProvider()
    {
        Monitor m;
        QString err;
        m.initialize(&err);
        const int before = m.settings().providers.size();
        const QString id = m.addProvider("deepseek", &err);
        QVERIFY(!id.isEmpty());
        QCOMPARE(m.settings().providers.size(), before + 1);
        QVERIFY(m.removeProvider(id));
        QCOMPARE(m.settings().providers.size(), before);
    }

    void corruptConfigIsBackedUpAndReported()
    {
        ScopedTestEnv env;
        const QString cfg = env.dir.path() + "/config.json";
        const QByteArray raw = "{\"providers\": [ this is not valid json";
        {
            QFile f(cfg);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(raw), qint64(raw.size()));
        }
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        const QJsonObject diag = m.diagnostics();
        QVERIFY(!diag.value("configError").toString().isEmpty());
        QVERIFY(diag.value("configError").toString().contains("corrupt"));
        const QString backup = diag.value("configBackup").toString();
        QVERIFY(backup.contains(".corrupt-"));
        QVERIFY(QFileInfo(backup).fileName().startsWith("config.json.corrupt-"));
        QVERIFY(QFile::exists(backup));
        QFile bf(backup);
        QVERIFY(bf.open(QIODevice::ReadOnly));
        QCOMPARE(bf.readAll(), raw);
        bf.close();
        QCOMPARE(modeOf(backup), mode_t(0600));
        QVERIFY(diag.value("configWarnings").isArray());

        // Defaults are active again and the rewritten config is valid and private.
        QCOMPARE(m.settings().providers.size(), 11);
        QCOMPARE(modeOf(cfg), mode_t(0600));
        QFile cf(cfg);
        QVERIFY(cf.open(QIODevice::ReadOnly));
        const QJsonDocument doc = QJsonDocument::fromJson(cf.readAll());
        QVERIFY(doc.isObject());
        QCOMPARE(doc.object().value("providers").toArray().size(), 11);
        // Diagnostics keeps reporting the preserved corrupt file across calls.
        QCOMPARE(m.diagnostics().value("configBackup").toString(), backup);
    }

    void invalidConfigValuesAreReportedNotSilentlyDropped()
    {
        ScopedTestEnv env;
        const QString cfg = env.dir.path() + "/config.json";
        QJsonObject o;
        o.insert("refreshSeconds", 5);
        o.insert("historyRetentionDays", 9999);
        o.insert("warnThreshold", 90);
        o.insert("highThreshold", 80);
        o.insert("criticalThreshold", 150);
        o.insert("exchangeRates", QJsonObject{{"EUR", -1.0}, {"GBP", 1.2}});
        o.insert("providers", QJsonArray{});
        {
            QFile f(cfg);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QJsonDocument(o).toJson());
        }
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        QCOMPARE(m.settings().refreshSeconds, 300);
        QCOMPARE(m.settings().historyRetentionDays, 90);
        QCOMPARE(m.settings().warnThreshold, 60);
        QCOMPARE(m.settings().highThreshold, 80);
        QCOMPARE(m.settings().criticalThreshold, 95);
        QVERIFY(!m.settings().exchangeRates.contains("EUR"));
        QCOMPARE(m.settings().exchangeRates.value("GBP"), 1.2);
        const QJsonObject diag = m.diagnostics();
        QVERIFY(diag.value("configError").toString().isEmpty());
        const QJsonArray warnings = diag.value("configWarnings").toArray();
        QVERIFY(warnings.size() >= 4);
    }

    void updateSettingsRejectsOutOfRange()
    {
        ScopedTestEnv env;
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        const QJsonObject original = m.settings().toJson();
        QJsonObject bad = original;
        bad.insert("refreshSeconds", 5);
        err.clear();
        QVERIFY(!m.updateSettings(bad, &err));
        QVERIFY(err.contains("refreshSeconds"));
        QCOMPARE(m.settings().refreshSeconds, 300);

        QJsonObject badThresholds = original;
        badThresholds.insert("warnThreshold", 90);
        err.clear();
        QVERIFY(!m.updateSettings(badThresholds, &err));
        QVERIFY(err.contains("threshold"));
        QCOMPARE(m.settings().warnThreshold, 60);

        QJsonObject badBudget = original;
        QJsonArray providers = badBudget.value("providers").toArray();
        QJsonObject p = providers.first().toObject();
        p.insert("monthlyBudget", -3.0);
        providers[0] = p;
        badBudget.insert("providers", providers);
        err.clear();
        QVERIFY(!m.updateSettings(badBudget, &err));
        QVERIFY(err.contains("monthlyBudget"));
        QCOMPARE(m.settings().providers.first().monthlyBudget, 0.0);

        QJsonObject badRate = original;
        badRate.insert("exchangeRates", QJsonObject{{"EUR", -0.5}});
        err.clear();
        QVERIFY(!m.updateSettings(badRate, &err));
        QVERIFY(err.contains("exchangeRates"));

        // Rejected saves never touch the valid config on disk.
        SettingsStore store(cfgPath(env));
        const SettingsLoadResult loaded = store.loadWithInfo();
        QVERIFY(loaded.error.isEmpty());
        QVERIFY(loaded.warnings.isEmpty());
        QCOMPARE(loaded.settings.refreshSeconds, 300);
    }

    void hermesSetupInfoRespectsCustomDbPath()
    {
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString customDb = tmp.filePath("custom-state.db");
        {
            QFile f(customDb);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("placeholder");
        }

        QJsonObject sjson = m.settings().toJson();
        QJsonArray providers = sjson.value("providers").toArray();
        bool found = false;
        for (int i = 0; i < providers.size(); ++i) {
            QJsonObject p = providers[i].toObject();
            if (p.value("type").toString() == "hermes") {
                QJsonObject opts = p.value("options").toObject();
                opts.insert("dbPath", customDb);
                p.insert("options", opts);
                providers[i] = p;
                found = true;
            }
        }
        QVERIFY(found);
        sjson.insert("providers", providers);
        QVERIFY2(m.updateSettings(sjson, &err), qPrintable(err));

        const QJsonObject info = m.setupInfo();
        const QJsonObject hermes = info.value("hermes").toObject();
        QCOMPARE(hermes.value("localDbFound").toBool(), true);
        QCOMPARE(hermes.value("localDbPath").toString(), customDb);
        const QJsonObject providerInfo = info.value("providers").toObject()
                                            .value(hermes.value("providerId").toString("hermes")).toObject();
        QCOMPARE(providerInfo.value("localDbFound").toBool(), true);
        QCOMPARE(providerInfo.value("localDbPath").toString(), customDb);
    }

    void snapshotCacheIsPrivateAndAtomic()
    {
        ScopedTestEnv env;
        Monitor m;
        QString err;
        QVERIFY2(m.initialize(&err), qPrintable(err));
        ProviderSnapshot snap;
        snap.id = "opencode-go";
        snap.type = "opencode-go";
        snap.name = "OpenCode Go";
        snap.connection = "online";
        snap.authStatus = "authorized";
        snap.confidence = "live";
        snap.updatedAt = QDateTime::currentDateTimeUtc();
        m.handleSnapshotForTest(snap);
        const QString cachePath = SettingsStore::cacheDir() + "/snapshot.json";
        QVERIFY(QFile::exists(cachePath));
        QCOMPARE(modeOf(cachePath), mode_t(0600));
        QCOMPARE(modeOf(SettingsStore::cacheDir()), mode_t(0700));
        QFile f(cachePath);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray first = f.readAll();
        f.close();
        QVERIFY(!first.isEmpty());
        QVERIFY(QJsonDocument::fromJson(first).isObject());

        // A failed cache write keeps the previous snapshot intact.
        const QString cacheDir = SettingsStore::cacheDir();
        QCOMPARE(QFile::setPermissions(cacheDir, QFileDevice::ReadOwner | QFileDevice::ExeOwner), true);
        ProviderSnapshot second = snap;
        second.updatedAt = QDateTime::currentDateTimeUtc().addSecs(5);
        m.handleSnapshotForTest(second);
        QCOMPARE(QFile::setPermissions(cacheDir,
                                       QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                           | QFileDevice::ExeOwner), true);
        QFile f2(cachePath);
        QVERIFY(f2.open(QIODevice::ReadOnly));
        QCOMPARE(f2.readAll(), first);
    }

    void readOnlyModeDoesNotMutateState()
    {
        ScopedTestEnv env;
        const QString configPath = env.dir.path() + "/config.json";
        const QString historyPath = env.dir.path() + "/data/history.db";
        const QString cachePath = env.dir.path() + "/cache/snapshot.json";

        ProviderSnapshot first;
        first.id = "opencode-go";
        first.type = "opencode-go";
        first.name = "OpenCode Go";
        first.connection = "online";
        first.authStatus = "authorized";
        first.confidence = "live";
        first.updatedAt = QDateTime::currentDateTimeUtc();
        first.limits.append(percentLimit("opencode-rolling", "5-hour limit", "subscription", "rolling", 20,
                                         QDateTime::currentDateTimeUtc().addSecs(3600), "live"));
        DailyPoint day;
        day.date = QDate::currentDate();
        day.model = "test-model";
        day.inputTokens = 100;
        day.outputTokens = 50;
        day.requests = 1;
        day.cost = 0.25;
        day.currency = "USD";
        first.daily.append(day);

        // Phase 1: no config/history/cache exists yet. A read-only monitor must fetch and
        // expose the snapshot without creating any of those files or sending notifications.
        {
            Monitor m;
            m.setReadOnly(true);
            QString err;
            QVERIFY2(m.initialize(&err), qPrintable(err));
            MockNotificationSender sender;
            m.setNotificationSender(&sender);
            QSignalSpy spy(&m, &Monitor::notification);

            ProviderSnapshot alert = first;
            alert.limits[0] = percentLimit("opencode-rolling", "5-hour limit", "subscription", "rolling", 85,
                                           QDateTime::currentDateTimeUtc().addSecs(3600), "live");
            m.handleSnapshotForTest(alert);

            QCOMPARE(sender.attempts, 0);
            QCOMPARE(spy.count(), 0);
            QCOMPARE(m.notificationFailureCount(), 0);
            QVERIFY(!m.historyStore()->isOpen());
            QVERIFY(!QFileInfo::exists(configPath));
            QVERIFY(!QFileInfo::exists(historyPath));
            QVERIFY(!QFileInfo::exists(cachePath));
            const QJsonObject payload = m.snapshotPayload();
            QJsonObject found;
            for (const auto &v : payload.value("providers").toArray()) {
                if (v.toObject().value("id").toString() == "opencode-go")
                    found = v.toObject();
            }
            QVERIFY(!found.isEmpty());
            QCOMPARE(found.value("limits").toArray().first().toObject().value("percent").toDouble(), 85.0);
        }

        // Phase 2: an existing history/cache written by the daemon-like monitor is read
        // without adding rows, dedupe entries or rewriting the snapshot cache.
        {
            Monitor writer;
            QString err;
            QVERIFY2(writer.initialize(&err), qPrintable(err));
            writer.handleSnapshotForTest(first);
            QVERIFY(QFileInfo::exists(historyPath));
            QVERIFY(QFileInfo::exists(cachePath));
        }
        QFile cached(cachePath);
        QVERIFY(cached.open(QIODevice::ReadOnly));
        const QByteArray cachedBefore = cached.readAll();
        cached.close();

        {
            Monitor m;
            m.setReadOnly(true);
            QString err;
            QVERIFY2(m.initialize(&err), qPrintable(err));
            QVERIFY(m.historyStore()->isOpen());
            QVERIFY(m.historyStore()->isReadOnly());
            MockNotificationSender sender;
            m.setNotificationSender(&sender);
            QSignalSpy spy(&m, &Monitor::notification);

            ProviderSnapshot alert = first;
            alert.updatedAt = QDateTime::currentDateTimeUtc().addSecs(5);
            alert.limits[0] = percentLimit("opencode-rolling", "5-hour limit", "subscription", "rolling", 90,
                                           QDateTime::currentDateTimeUtc().addSecs(3600), "live");
            alert.daily[0].cost = 9.5;
            m.handleSnapshotForTest(alert);

            QCOMPARE(sender.attempts, 0);
            QCOMPARE(spy.count(), 0);
        }
        QFile cachedAfter(cachePath);
        QVERIFY(cachedAfter.open(QIODevice::ReadOnly));
        QCOMPARE(cachedAfter.readAll(), cachedBefore);
        cachedAfter.close();

        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "readonly_verify");
        db.setDatabaseName(historyPath);
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        QVERIFY2(db.open(), qPrintable(db.lastError().text()));
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral("SELECT COUNT(*), MAX(percent) FROM limit_history")));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toInt(), 1);
        QCOMPARE(q.value(1).toDouble(), 20.0);
        QVERIFY(q.exec(QStringLiteral("SELECT COUNT(*), SUM(cost) FROM daily_usage")));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toInt(), 1);
        QCOMPARE(q.value(1).toDouble(), 0.25);
        QVERIFY(q.exec(QStringLiteral("SELECT COUNT(*) FROM notifications")));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toInt(), 0);
        q.finish();
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase("readonly_verify");
    }

private:
    static QString cfgPath(const ScopedTestEnv &env)
    {
        return env.dir.path() + "/config.json";
    }
    QTemporaryDir m_dir;
};

QTEST_MAIN(TestMonitor)
#include "test_monitor.moc"
