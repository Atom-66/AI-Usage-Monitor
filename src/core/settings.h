#pragma once

#include "core/model.h"

#include <QString>

namespace aium {

class SettingsStore {
public:
    explicit SettingsStore(const QString &configPath = QString());
    QString configPath() const { return m_path; }
    AppSettings load() const;
    bool save(const AppSettings &settings, QString *error = nullptr) const;
    static QString defaultConfigPath();
    static QString dataDir();
    static QString cacheDir();

private:
    QString m_path;
};

} // namespace aium
