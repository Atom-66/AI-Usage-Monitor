#pragma once

#include "core/model.h"
#include "core/settings.h"
#include "core/secretstore.h"
#include "core/historystore.h"
#include "core/notifications.h"

#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>

namespace aium {

class Provider;

class Monitor : public QObject {
    Q_OBJECT
public:
    explicit Monitor(QObject *parent = nullptr);
    ~Monitor() override;

    // Read-only queries (`snapshot --direct`) must not mutate any user state: no config
    // write, no history/cache/notification dedupe writes and no notifications sent.
    void setReadOnly(bool readOnly) { m_readOnly = readOnly; }
    bool isReadOnly() const { return m_readOnly; }
    bool hasEnabledProvider(const QString &id) const { return m_providers.contains(id); }

    bool initialize(QString *error = nullptr);
    void start();

    AppSettings settings() const { return m_settings; }
    bool updateSettings(const QJsonObject &settingsJson, QString *error = nullptr);
    void reloadProviders();

    QJsonObject snapshotPayload() const;
    QString snapshotJsonString() const;
    QJsonObject appletPayload() const;
    QString appletJsonString() const;
    QJsonObject providerTypes() const;
    QJsonArray providerTypesArray() const;
    QJsonObject diagnostics() const;
    QJsonObject historyStats(int days) const;
    QJsonObject subscriptionsView() const;
    QJsonObject setupInfo() const;
    QString useExistingAuth(const QString &providerId, QString *error = nullptr);
    QString setCodexAuth(const QString &providerId, const QString &authJson, QString *error = nullptr);
    bool disconnectProvider(const QString &providerId, QString *error = nullptr);
    bool exportHistory(const QString &path, int days, QString *error = nullptr) const;

    QString refreshProvider(const QString &id, bool manual = true);
    void refreshAll(bool manual = true);

    QString setProviderSecret(const QString &providerId, const QString &secret, QString *error = nullptr);
    bool removeProviderSecret(const QString &providerId, QString *error = nullptr);
    QString addProvider(const QString &type, QString *error = nullptr);
    bool removeProvider(const QString &id);

    HistoryStore *historyStore() { return &m_history; }
    SecretStore *secretStore() { return &m_secrets; }
    // Overrides the notification transport (tests use a mock sender). Not owned.
    void setNotificationSender(NotificationSender *sender) { m_sender = sender ? sender : &m_defaultSender; }
    int notificationFailureCount() const { return m_notificationFailures; }

    // Test hooks
    void setNowProvider(std::function<qint64()> nowFn) { m_nowFn = std::move(nowFn); }
    void handleSnapshotForTest(const ProviderSnapshot &snap) { handleSnapshot(snap); }
    void tickForTest() { tick(); }
    void setAutoStartProviders(bool on) { m_autoFetch = on; }
    static qint64 backoffSeconds(int intervalSeconds, int failures);
    int providerCount() const { return m_providers.size(); }
    qint64 nextDueForTest(const QString &id) const { return m_nextDue.value(id, 0); }
    int errorCountForTest(const QString &id) const { return m_errorCount.value(id, 0); }
    bool isBusy() const {
        for (auto busy : m_inFlight)
            if (busy)
                return true;
        return false;
    }

signals:
    void snapshotChanged();
    void notification(const QString &title, const QString &body, const QString &key);

private slots:
    void tick();

private:
    Provider *createProvider(const ProviderConfig &cfg);
    QString fetchProvider(const QString &id, bool manual, bool force);
    void setupDefaultProviders();
    void scheduleProvider(const QString &id, bool immediate);
    qint64 nowSecs() const;
    void handleSnapshot(const ProviderSnapshot &snap);
    void applyClearedSecretState(const ProviderConfig &cfg, Provider *prov);
    QJsonArray providersPayload(QDateTime *lastSync) const;
    void applyPolicy(ProviderSnapshot &snap, const ProviderConfig &cfg) const;
    const ProviderConfig *findConfig(const QString &id) const;
    int effectiveInterval(const ProviderConfig &cfg) const;
    QString persistSnapshot();

    SettingsStore m_settingsStore;
    SecretStore m_secrets;
    HistoryStore m_history;
    NotificationEngine m_engine;
    NotificationSender m_defaultSender;
    NotificationSender *m_sender = &m_defaultSender;
    int m_notificationFailures = 0;
    QSet<QString> m_notifyFailureLogged;
    AppSettings m_settings;
    QString m_configError;
    QString m_configBackup;
    QStringList m_configWarnings;
    QTimer m_timer;
    QMap<QString, Provider *> m_providers;
    QMap<QString, ProviderSnapshot> m_snapshots;
    QMap<QString, bool> m_inFlight;
    QMap<QString, qint64> m_nextDue;
    QMap<QString, qint64> m_lastAttempt;
    QMap<QString, int> m_errorCount;
    QMap<QString, QJsonObject> m_loadedConfigs;
    QMap<QString, int> m_loadedIntervals;
    qint64 m_lastTickWall = 0;
    bool m_autoFetch = true;
    bool m_readOnly = false;
    std::function<qint64()> m_nowFn;
};

} // namespace aium
