#include "core/provider.h"
#include "core/secretstore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>

namespace aium {

Provider::Provider(const ProviderConfig &config, SecretStore *secrets, QObject *parent)
    : QObject(parent), m_secrets(secrets), m_config(config)
{
}

QString Provider::optionString(const QString &key, const QString &fallback) const
{
    return m_config.options.value(key).toString(fallback);
}

QString Provider::expandPath(const QString &path) const
{
    if (path.isEmpty())
        return {};
    QString p = path;
    if (p.startsWith("~/"))
        p = QDir::homePath() + p.mid(1);
    return p;
}

QString Provider::secretValue(const QString &key) const
{
    if (key.isEmpty())
        return {};
    if (m_secrets) {
        const QString value = m_secrets->get(key);
        if (!value.isEmpty())
            return value;
    }
    return {};
}

QString Provider::resolveSecret() const
{
    // 1. Explicit environment variable (user-opt-in).
    if (m_config.useEnvironment && !m_config.envVar.isEmpty()) {
        const QString v = qEnvironmentVariable(m_config.envVar.toUtf8().constData()).trimmed();
        if (!v.isEmpty())
            return v;
    }
    // 2. Standard provider environment variables.
    if (!m_config.envVar.isEmpty()) {
        const QString v = qEnvironmentVariable(m_config.envVar.toUtf8().constData()).trimmed();
        if (!v.isEmpty())
            return v;
    }
    // 3. Secret store / KWallet / Secret Service.
    const QString fromStore = secretValue(m_config.secretKey).trimmed();
    if (!fromStore.isEmpty())
        return fromStore;
    // 4. Existing authorized CLI key file (read-only, user configured).
    const QString keyFile = expandPath(optionString("keyFile"));
    if (!keyFile.isEmpty()) {
        QFile f(keyFile);
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString v = QString::fromUtf8(f.readAll()).trimmed();
            if (!v.isEmpty())
                return v;
        }
    }
    return {};
}

QString Provider::existingSecret(QString *source) const
{
    if (source)
        source->clear();
    return {};
}

QString Provider::secretSourceDescription() const
{
    if (m_config.useEnvironment && !m_config.envVar.isEmpty()
        && !qEnvironmentVariable(m_config.envVar.toUtf8().constData()).trimmed().isEmpty())
        return "env:" + m_config.envVar;
    if (!m_config.envVar.isEmpty() && !qEnvironmentVariable(m_config.envVar.toUtf8().constData()).trimmed().isEmpty())
        return "env:" + m_config.envVar;
    if (m_secrets && !m_secrets->get(m_config.secretKey).trimmed().isEmpty())
        return "secret-store";
    const QString keyFile = expandPath(optionString("keyFile"));
    if (!keyFile.isEmpty() && QFileInfo::exists(keyFile))
        return "key-file";
    return "missing";
}

bool Provider::hasSecret() const
{
    return !resolveSecret().isEmpty();
}

ProviderSnapshot Provider::baseSnapshot() const
{
    ProviderSnapshot s;
    s.id = m_config.id;
    s.type = type();
    s.name = m_config.name.isEmpty() ? displayName() : m_config.name;
    s.icon = m_config.icon.isEmpty() ? defaultIcon() : m_config.icon;
    s.account = m_config.accountLabel;
    s.capabilities = declaredCapabilities();
    s.updatedAt = QDateTime::currentDateTimeUtc();
    return s;
}

void Provider::markUnavailable(ProviderSnapshot &s, const QString &field, const QString &reason) const
{
    s.unavailable.append(field + ": " + reason);
}

} // namespace aium
