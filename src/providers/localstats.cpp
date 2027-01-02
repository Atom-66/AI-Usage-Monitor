#include "providers/localstats.h"
#include "core/settings.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QMutex>
#include <QMutexLocker>

namespace aium {
namespace localstats {

namespace {

struct Entry {
    QString signature;
    ProviderSnapshot snapshot;
};

QString fileStamp(const QString &path)
{
    QFileInfo fi(path);
    if (!fi.exists())
        return path + QStringLiteral(":-");
    return path + QStringLiteral(":") + QString::number(fi.size()) + QStringLiteral(":")
           + QString::number(fi.lastModified().toMSecsSinceEpoch()) + QStringLiteral(":")
           + QString::number(fi.birthTime().toMSecsSinceEpoch());
}

QHash<QString, Entry> &cache()
{
    static QHash<QString, Entry> c;
    return c;
}

QMutex &cacheMutex()
{
    static QMutex m;
    return m;
}

quint64 &hitCounter()
{
    static quint64 n = 0;
    return n;
}

quint64 &missCounter()
{
    static quint64 n = 0;
    return n;
}

} // namespace

QString databaseSignature(const QString &path)
{
    return fileStamp(path) + QStringLiteral("|") + fileStamp(path + QStringLiteral("-wal"))
           + QStringLiteral("|") + fileStamp(path + QStringLiteral("-shm"));
}

QString combineSignatures(const QStringList &signatures)
{
    return signatures.join(QStringLiteral("||"));
}

QString logCacheDir(const QString &overrideDir)
{
    QString dir = overrideDir.trimmed();
    if (dir.isEmpty())
        dir = SettingsStore::dataDir() + QStringLiteral("/cache");
    QDir().mkpath(dir);
    return dir;
}

bool loadJsonCache(const QString &path, QJsonObject &out)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return false;
    out = doc.object();
    return true;
}

bool saveJsonCache(const QString &path, const QJsonObject &obj)
{
    QString err;
    const QByteArray data = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    return writePrivateFileAtomic(path, data, &err);
}

bool lookupSnapshot(const QString &key, const QString &signature, ProviderSnapshot &out)
{
    QMutexLocker lock(&cacheMutex());
    const auto it = cache().constFind(key);
    if (it != cache().constEnd() && it->signature == signature) {
        out = it->snapshot;
        ++hitCounter();
        return true;
    }
    ++missCounter();
    return false;
}

void storeSnapshot(const QString &key, const QString &signature, const ProviderSnapshot &snap)
{
    QMutexLocker lock(&cacheMutex());
    Entry e;
    e.signature = signature;
    e.snapshot = snap;
    cache().insert(key, e);
}

void mergeSnapshot(ProviderSnapshot &dst, const ProviderSnapshot &src)
{
    dst.hasTokens = src.hasTokens;
    dst.inputTokens = src.inputTokens;
    dst.outputTokens = src.outputTokens;
    dst.cacheReadTokens = src.cacheReadTokens;
    dst.cacheCreationTokens = src.cacheCreationTokens;
    dst.reasoningTokens = src.reasoningTokens;
    dst.requests = src.requests;
    dst.models = src.models;
    dst.daily = src.daily;
    dst.hasCosts = src.hasCosts;
    dst.costCurrency = src.costCurrency;
    dst.costToday = src.costToday;
    dst.costWeek = src.costWeek;
    dst.costMonth = src.costMonth;
    for (const auto &u : src.unavailable)
        dst.unavailable.append(u);
    for (auto it = src.extras.constBegin(); it != src.extras.constEnd(); ++it)
        dst.extras.insert(it.key(), it.value());
}

quint64 hits()
{
    QMutexLocker lock(&cacheMutex());
    return hitCounter();
}

quint64 misses()
{
    QMutexLocker lock(&cacheMutex());
    return missCounter();
}

void resetCounters()
{
    QMutexLocker lock(&cacheMutex());
    hitCounter() = 0;
    missCounter() = 0;
}

void clear()
{
    QMutexLocker lock(&cacheMutex());
    cache().clear();
}

} // namespace localstats
} // namespace aium
