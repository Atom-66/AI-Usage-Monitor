#include "core/settings.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSaveFile>
#include <QStandardPaths>

namespace aium {

namespace {
constexpr QFileDevice::Permissions kPrivateFile =
    QFileDevice::ReadOwner | QFileDevice::WriteOwner;
constexpr QFileDevice::Permissions kPrivateDir =
    QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
constexpr QFileDevice::Permissions kLooseDirBits =
    QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup
    | QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;

// Tighten a directory to 0700 when it grants access to group/other. Directories that
// are already restrictive (e.g. read-only 0500 for a failure test) are left untouched.
void tightenDir(const QString &dir)
{
    if (dir.isEmpty())
        return;
    const QFileDevice::Permissions perms = QFile::permissions(dir);
    if (perms & kLooseDirBits)
        QFile::setPermissions(dir, kPrivateDir);
}

QString nextCorruptBackupPath(const QString &configPath)
{
    const QString base = configPath + QStringLiteral(".corrupt-")
                         + QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    QString candidate = base;
    int suffix = 1;
    while (QFileInfo::exists(candidate)) {
        candidate = base + QStringLiteral("-") + QString::number(suffix++);
    }
    return candidate;
}
} // namespace

bool writePrivateFileAtomic(const QString &path, const QByteArray &data, QString *error)
{
    const QString dir = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(dir)) {
        if (error)
            *error = QStringLiteral("cannot create directory %1").arg(dir);
        return false;
    }
    tightenDir(dir);
    // Keep the target owner-only before the swap so QSaveFile never carries looser
    // permissions from a legacy file into the atomic replace window.
    if (QFileInfo::exists(path))
        QFile::setPermissions(path, kPrivateFile);
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    const qint64 written = f.write(data);
    if (written != data.size()) {
        if (error)
            *error = f.errorString().isEmpty()
                         ? QStringLiteral("short write to %1").arg(path)
                         : f.errorString();
        f.cancelWriting();
        return false;
    }
    if (!f.commit()) {
        if (error)
            *error = f.errorString().isEmpty()
                         ? QStringLiteral("cannot atomically replace %1").arg(path)
                         : f.errorString();
        return false;
    }
    QFile::setPermissions(path, kPrivateFile);
    return true;
}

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
    tightenDir(dir);
    return dir;
}

SettingsLoadResult SettingsStore::loadWithInfo() const
{
    SettingsLoadResult result;
    QFile f(m_path);
    if (!f.exists()) {
        result.settings = AppSettings().withDefaults();
        return result;
    }
    if (!f.open(QIODevice::ReadOnly)) {
        result.error = QStringLiteral("cannot read config %1: %2").arg(m_path, f.errorString());
        result.settings = AppSettings().withDefaults();
        return result;
    }
    const QByteArray raw = f.readAll();
    f.close();

    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        const QString reason = parseError.error != QJsonParseError::NoError
                                   ? parseError.errorString()
                                   : QStringLiteral("root is not a JSON object");
        const QString backup = nextCorruptBackupPath(m_path);
        if (writePrivateFileAtomic(backup, raw)) {
            result.backupPath = backup;
            result.error = QStringLiteral("config %1 is corrupt (%2); preserved copy at %3, defaults loaded")
                               .arg(m_path, reason, backup);
        } else {
            result.error = QStringLiteral("config %1 is corrupt (%2) and the copy could not be saved; original left untouched")
                               .arg(m_path, reason);
        }
        result.settings = AppSettings().withDefaults();
        return result;
    }

    result.settings = AppSettings::fromJson(doc.object()).withDefaults(&result.warnings);
    return result;
}

AppSettings SettingsStore::load(QStringList *warnings) const
{
    const SettingsLoadResult result = loadWithInfo();
    if (warnings) {
        *warnings = result.warnings;
        if (!result.error.isEmpty())
            warnings->prepend(result.error);
    }
    return result.settings;
}

bool SettingsStore::save(const AppSettings &settings, QString *error) const
{
    QString validationError;
    if (!settings.validate(&validationError)) {
        if (error)
            *error = validationError;
        return false;
    }
    const QByteArray data = QJsonDocument(settings.toJson()).toJson(QJsonDocument::Indented);
    return writePrivateFileAtomic(m_path, data, error);
}

} // namespace aium
