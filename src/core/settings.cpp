#include "core/settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QStandardPaths>

namespace aium {

SettingsStore::SettingsStore(const QString &configPath)
    : m_path(configPath.isEmpty() ? defaultConfigPath() : configPath)
{
}

QString SettingsStore::defaultConfigPath()
{
    const QByteArray override = qgetenv("AIUM_CONFIG");
    if (!override.isEmpty())
        return QString::fromLocal8Bit(override);
    return QDir::homePath() + "/.config/ai-usage-monitor/config.json";
}

QString SettingsStore::dataDir()
{
    const QByteArray override = qgetenv("AIUM_DATA_DIR");
    QString dir = override.isEmpty() ? QDir::homePath() + "/.local/share/ai-usage-monitor"
                                     : QString::fromLocal8Bit(override);
    QDir().mkpath(dir);
    return dir;
}

QString SettingsStore::cacheDir()
{
    const QByteArray override = qgetenv("AIUM_CACHE_DIR");
    QString dir = override.isEmpty() ? QDir::homePath() + "/.cache/ai-usage-monitor"
                                     : QString::fromLocal8Bit(override);
    QDir().mkpath(dir);
    return dir;
}

AppSettings SettingsStore::load() const
{
    QFile f(m_path);
    if (!f.open(QIODevice::ReadOnly))
        return AppSettings().withDefaults();
    const auto doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return AppSettings().withDefaults();
    return AppSettings::fromJson(doc.object()).withDefaults();
}

bool SettingsStore::save(const AppSettings &settings, QString *error) const
{
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    const QByteArray data = QJsonDocument(settings.toJson()).toJson(QJsonDocument::Indented);
    QFile f(m_path + ".tmp");
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(data);
    f.close();
    QFile::remove(m_path);
    if (!f.rename(m_path)) {
        if (error)
            *error = QStringLiteral("cannot rename config file");
        return false;
    }
    return true;
}

} // namespace aium
