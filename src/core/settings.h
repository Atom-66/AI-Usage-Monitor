#pragma once

#include "core/model.h"

#include <QString>
#include <QStringList>

namespace aium {

// Writes data to path through QSaveFile (atomic replace, no direct-write fallback)
// with owner-only permissions (0600) on the file and 0700 on its directory.
bool writePrivateFileAtomic(const QString &path, const QByteArray &data,
                            QString *error = nullptr);

struct SettingsLoadResult {
    AppSettings settings;
    QString error;        // unreadable or corrupt config (non-fatal: defaults are loaded)
    QString backupPath;   // preserved copy of a corrupt config, if one was written
    QStringList warnings; // validation problems that were normalized
};

class SettingsStore {
public:
    explicit SettingsStore(const QString &configPath = QString());
    QString configPath() const { return m_path; }
    AppSettings load(QStringList *warnings = nullptr) const;
    SettingsLoadResult loadWithInfo() const;
    bool save(const AppSettings &settings, QString *error = nullptr) const;
    static QString defaultConfigPath();
    static QString dataDir();
    static QString cacheDir();

private:
    QString m_path;
};

} // namespace aium
