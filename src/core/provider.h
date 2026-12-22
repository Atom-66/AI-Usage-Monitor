#pragma once

#include "core/model.h"

#include <QObject>
#include <functional>

namespace aium {

class SecretStore;

class Provider : public QObject {
    Q_OBJECT
public:
    using Done = std::function<void(ProviderSnapshot)>;

    Provider(const ProviderConfig &config, SecretStore *secrets, QObject *parent = nullptr);
    ~Provider() override = default;

    virtual QString type() const = 0;
    virtual QString displayName() const = 0;
    virtual QString defaultIcon() const = 0;
    virtual Capability declaredCapabilities() const = 0;
    virtual void fetch(Done done) = 0;

    ProviderConfig config() const { return m_config; }
    void setConfig(const ProviderConfig &cfg) { m_config = cfg; }
    QString id() const { return m_config.id; }

    /** Resolve the API key/token from environment, configured key file, or the secret store. */
    virtual QString resolveSecret() const;
    virtual QString secretSourceDescription() const;
    virtual QString existingSecret(QString *source = nullptr) const;
    bool hasSecret() const;

protected:
    ProviderSnapshot baseSnapshot() const;
    void markUnavailable(ProviderSnapshot &s, const QString &field, const QString &reason) const;
    QString optionString(const QString &key, const QString &fallback = QString()) const;
    QString expandPath(const QString &path) const;
    QString secretValue(const QString &key) const;
    SecretStore *m_secrets = nullptr;
    ProviderConfig m_config;
};

} // namespace aium
