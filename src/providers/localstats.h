#pragma once

#include "core/model.h"

#include <QJsonObject>
#include <QString>

namespace aium {
namespace localstats {

// File signature (path, size, mtime, birth time) for a SQLite database including
// its -wal and -shm sidecar files. Any change to the database changes the signature.
QString databaseSignature(const QString &path);
QString combineSignatures(const QStringList &signatures);

// Cache directory for local log/log-reader caches (defaults to dataDir()/cache).
QString logCacheDir(const QString &overrideDir = QString());
bool loadJsonCache(const QString &path, QJsonObject &out);
bool saveJsonCache(const QString &path, const QJsonObject &obj);

// In-memory cache for aggregated SQLite local statistics, keyed by a stable
// identifier (provider + path) and invalidated whenever the database signature
// changes. Avoids repeating heavy GROUP BY aggregations on every poll.
bool lookupSnapshot(const QString &key, const QString &signature, ProviderSnapshot &out);
void storeSnapshot(const QString &key, const QString &signature, const ProviderSnapshot &snap);
void mergeSnapshot(ProviderSnapshot &dst, const ProviderSnapshot &src);

quint64 hits();
quint64 misses();
void resetCounters();
void clear();

} // namespace localstats
} // namespace aium
