#pragma once

#include <QMap>
#include <QObject>
#include <QString>

namespace aium {

/**
 * Secure storage for API keys and tokens.
 *
 * Resolution order for writes:
 *   1. KWallet 6 (org.kde.kwalletd6 D-Bus, wallet "kdewallet", folder "ai-usage-monitor")
 *   2. KWallet 5 (org.kde.kwalletd5)
 *   3. Secret Service via the `secret-tool` helper (libsecret)
 *   4. In-process memory only when AIUM_ALLOW_MEMORY_SECRETS=1 (tests/headless)
 *
 * Removal checks every available backend (KWallet 6, KWallet 5 and secret-tool)
 * and only reports success when each backend confirms the entry is gone.
 *
 * Secrets are never written to configuration files, logs or snapshots.
 */
class SecretStore : public QObject {
    Q_OBJECT
public:
    explicit SecretStore(QObject *parent = nullptr);

    QString get(const QString &key) const;
    bool set(const QString &key, const QString &value, QString *error = nullptr);
    bool remove(const QString &key, QString *error = nullptr);
    QString backendName() const;
    bool persistentBackendAvailable() const;
    static QString maskSecret(const QString &value);

private:
    QString kwalletGet(const QString &key, const QString &service, const QString &interface) const;
    bool kwalletSet(const QString &key, const QString &value, QString *error);
    bool kwalletRemove(const QString &key, const QString &service, const QString &iface, QString *error) const;
    QString secretToolGet(const QString &key) const;
    bool secretToolSet(const QString &key, const QString &value, QString *error);
    bool secretToolRemove(const QString &key, QString *error);
    bool toolExists(const QString &name) const;

    mutable QMap<QString, QString> m_memory;
    bool m_memoryAllowed = false;
    mutable QString m_lastBackend;
};

} // namespace aium
