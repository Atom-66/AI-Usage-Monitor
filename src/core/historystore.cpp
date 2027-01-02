#include "core/historystore.h"
#include "core/settings.h"

#include <QDateTime>
#include <QMutexLocker>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QFileInfo>
#include <QTimeZone>
#include <limits>

namespace aium {

HistoryStore::HistoryStore(const QString &path)
    : m_path(path.isEmpty() ? SettingsStore::dataDir() + "/history.db" : path)
{
}

HistoryStore::~HistoryStore()
{
    if (m_db.isValid()) {
        const QString name = m_db.connectionName();
        m_db.close();
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase(name);
    }
}

bool HistoryStore::open(QString *error)
{
    QMutexLocker lock(&m_mutex);
    if (m_open)
        return true;
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    if (!m_db.isValid())
        m_db = QSqlDatabase::addDatabase("QSQLITE", "aium_history");
    m_db.setDatabaseName(m_path);
    if (!m_db.open()) {
        if (error)
            *error = m_db.lastError().text();
        return false;
    }
    if (!ensureSchema(error))
        return false;
    m_open = true;
    return true;
}

bool HistoryStore::openReadOnly(QString *error)
{
    QMutexLocker lock(&m_mutex);
    if (m_open)
        return true;
    if (!QFileInfo::exists(m_path))
        return true; // no history yet: stay closed, never create the database file
    if (!m_db.isValid())
        m_db = QSqlDatabase::addDatabase("QSQLITE", "aium_history");
    m_db.setDatabaseName(m_path);
    m_db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
    if (!m_db.open()) {
        if (error)
            *error = m_db.lastError().text();
        return false;
    }
    m_readOnly = true;
    m_open = true;
    return true;
}

bool HistoryStore::ensureSchema(QString *error)
{
    QSqlQuery q(m_db);
    QSqlQuery p(m_db);
    p.exec("PRAGMA journal_mode=WAL");
    p.exec("PRAGMA synchronous=NORMAL");
    const QStringList stmts = {
        "CREATE TABLE IF NOT EXISTS snapshot_cache (key TEXT PRIMARY KEY, json TEXT NOT NULL, updated_at INTEGER NOT NULL)",
        "CREATE TABLE IF NOT EXISTS limit_history (provider_id TEXT NOT NULL, limit_id TEXT NOT NULL, ts INTEGER NOT NULL, percent REAL, used REAL, max REAL, unit TEXT, source TEXT, resets_at INTEGER)",
        "CREATE INDEX IF NOT EXISTS idx_limit_history ON limit_history(provider_id, limit_id, ts)",
        "CREATE TABLE IF NOT EXISTS daily_usage (provider_id TEXT NOT NULL, day TEXT NOT NULL, model TEXT NOT NULL, input_tokens INTEGER DEFAULT 0, output_tokens INTEGER DEFAULT 0, requests INTEGER DEFAULT 0, cost REAL DEFAULT 0, currency TEXT, PRIMARY KEY(provider_id, day, model))",
        "CREATE TABLE IF NOT EXISTS notifications (key TEXT PRIMARY KEY, sent_at INTEGER NOT NULL)",
    };
    for (const QString &sql : stmts) {
        if (!q.exec(sql)) {
            if (error)
                *error = q.lastError().text();
            return false;
        }
    }
    return true;
}

void HistoryStore::saveSnapshotCache(const QJsonObject &snapshot)
{
    QMutexLocker lock(&m_mutex);
    if (!m_open || m_readOnly)
        return;
    QSqlQuery q(m_db);
    q.prepare("INSERT INTO snapshot_cache(key, json, updated_at) VALUES('latest', ?, ?) "
              "ON CONFLICT(key) DO UPDATE SET json=excluded.json, updated_at=excluded.updated_at");
    q.addBindValue(QString::fromUtf8(QJsonDocument(snapshot).toJson(QJsonDocument::Compact)));
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.exec();
}

QJsonObject HistoryStore::loadSnapshotCache() const
{
    QMutexLocker lock(&m_mutex);
    if (!m_open)
        return {};
    QSqlQuery q(m_db);
    if (!q.exec("SELECT json FROM snapshot_cache WHERE key='latest'"))
        return {};
    if (q.next())
        return QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object();
    return {};
}

void HistoryStore::recordSnapshot(const ProviderSnapshot &snap)
{
    QMutexLocker lock(&m_mutex);
    if (!m_open || m_readOnly)
        return;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QSqlQuery lq(m_db);
    lq.prepare("INSERT INTO limit_history(provider_id, limit_id, ts, percent, used, max, unit, source, resets_at) "
               "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)");
    for (const auto &l : snap.limits) {
        if (l.hidden || (!l.hasPercent && !l.hasUsed))
            continue;
        lq.addBindValue(snap.id);
        lq.addBindValue(l.id);
        lq.addBindValue(now);
        lq.addBindValue(l.hasPercent ? QVariant(l.percent) : QVariant());
        lq.addBindValue(l.hasUsed ? QVariant(l.used) : QVariant());
        lq.addBindValue(l.hasMax ? QVariant(l.max) : QVariant());
        lq.addBindValue(l.unit);
        lq.addBindValue(l.source);
        lq.addBindValue(l.resetsAt.isValid() ? QVariant(l.resetsAt.toSecsSinceEpoch()) : QVariant());
        lq.exec();
    }
    QSqlQuery dq(m_db);
    dq.prepare("INSERT INTO daily_usage(provider_id, day, model, input_tokens, output_tokens, requests, cost, currency) "
               "VALUES(?, ?, ?, ?, ?, ?, ?, ?) "
               "ON CONFLICT(provider_id, day, model) DO UPDATE SET "
               "input_tokens=excluded.input_tokens, output_tokens=excluded.output_tokens, "
               "requests=excluded.requests, cost=excluded.cost, currency=excluded.currency");
    // Persist only a genuine provider-reported daily series. Per-model totals in
    // snap.models are cumulative (e.g. month-to-date billing aggregates such as
    // GitHub Copilot) and carry no day, so they must never be written into
    // daily_usage as if they were today's usage.
    for (const auto &d : snap.daily) {
        if (!d.date.isValid())
            continue;
        // Never let an all-zero row (failed/partial snapshot) overwrite real history.
        if (d.inputTokens == 0 && d.outputTokens == 0 && d.requests == 0 && d.cost == 0.0)
            continue;
        dq.addBindValue(snap.id);
        dq.addBindValue(d.date.toString(Qt::ISODate));
        dq.addBindValue(d.model.isEmpty() ? QStringLiteral("(unknown)") : d.model);
        dq.addBindValue(d.inputTokens);
        dq.addBindValue(d.outputTokens);
        dq.addBindValue(d.requests);
        dq.addBindValue(d.cost);
        dq.addBindValue(d.currency);
        dq.exec();
    }
}

void HistoryStore::prune(int retentionDays)
{
    QMutexLocker lock(&m_mutex);
    if (!m_open || m_readOnly)
        return;
    const qint64 cutoff = QDateTime::currentSecsSinceEpoch() - qint64(qMax(1, retentionDays)) * 86400;
    QSqlQuery q(m_db);
    q.prepare("DELETE FROM limit_history WHERE ts < ?");
    q.addBindValue(cutoff);
    q.exec();
    QSqlQuery dq(m_db);
    dq.prepare("DELETE FROM daily_usage WHERE day < ?");
    dq.addBindValue(QDate::currentDate().addDays(-qMax(1, retentionDays)).toString(Qt::ISODate));
    dq.exec();
}

QJsonObject HistoryStore::historyStats(int days) const
{
    QJsonObject result;
    result.insert("days", days);
    QJsonArray dailyArr, providerArr, modelArr, limitSeries, forecasts;
    QMutexLocker lock(&m_mutex);
    if (!m_open) {
        result.insert("daily", dailyArr);
        result.insert("providers", providerArr);
        result.insert("models", modelArr);
        result.insert("limits", limitSeries);
        result.insert("forecast", forecasts);
        return result;
    }
    const QDate fromDate = QDate::currentDate().addDays(-qMax(1, days) + 1);
    // History timestamps are epoch seconds; the requested range starts at local midnight,
    // not UTC midnight, so the window matches the local days used by daily_usage.
    const qint64 fromEpoch = QDateTime(fromDate, QTime(0, 0), QTimeZone::systemTimeZone()).toSecsSinceEpoch();
    // Never sum costs across currencies: every aggregate is grouped by currency too.
    const QString currencyExpr = "CASE WHEN currency IS NULL OR currency = '' THEN 'USD' ELSE currency END";

    QSqlQuery dq(m_db);
    dq.prepare("SELECT day, " + currencyExpr + ", SUM(input_tokens), SUM(output_tokens), SUM(requests), SUM(cost) "
               "FROM daily_usage WHERE day >= ? GROUP BY day, " + currencyExpr + " ORDER BY day, " + currencyExpr);
    dq.addBindValue(fromDate.toString(Qt::ISODate));
    if (dq.exec()) {
        while (dq.next()) {
            dailyArr.append(QJsonObject{{"date", dq.value(0).toString()},
                                        {"currency", dq.value(1).toString()},
                                        {"inputTokens", double(dq.value(2).toLongLong())},
                                        {"outputTokens", double(dq.value(3).toLongLong())},
                                        {"requests", double(dq.value(4).toLongLong())},
                                        {"cost", dq.value(5).toDouble()}});
        }
    }

    QSqlQuery pq(m_db);
    pq.prepare("SELECT provider_id, " + currencyExpr + ", SUM(input_tokens), SUM(output_tokens), SUM(requests), SUM(cost) "
               "FROM daily_usage WHERE day >= ? GROUP BY provider_id, " + currencyExpr
               + " ORDER BY SUM(cost) DESC");
    pq.addBindValue(fromDate.toString(Qt::ISODate));
    if (pq.exec()) {
        while (pq.next()) {
            providerArr.append(QJsonObject{{"provider", pq.value(0).toString()},
                                           {"currency", pq.value(1).toString()},
                                           {"inputTokens", double(pq.value(2).toLongLong())},
                                           {"outputTokens", double(pq.value(3).toLongLong())},
                                           {"requests", double(pq.value(4).toLongLong())},
                                           {"cost", pq.value(5).toDouble()}});
        }
    }

    QSqlQuery mq(m_db);
    mq.prepare("SELECT model, " + currencyExpr + ", SUM(input_tokens), SUM(output_tokens), SUM(cost) "
               "FROM daily_usage WHERE day >= ? GROUP BY model, " + currencyExpr
               + " ORDER BY SUM(input_tokens)+SUM(output_tokens) DESC LIMIT 30");
    mq.addBindValue(fromDate.toString(Qt::ISODate));
    if (mq.exec()) {
        while (mq.next()) {
            modelArr.append(QJsonObject{{"model", mq.value(0).toString()},
                                        {"currency", mq.value(1).toString()},
                                        {"inputTokens", double(mq.value(2).toLongLong())},
                                        {"outputTokens", double(mq.value(3).toLongLong())},
                                        {"cost", mq.value(4).toDouble()}});
        }
    }

    // Limit history + projections (clearly labelled estimates).
    QSqlQuery lq(m_db);
    lq.prepare("SELECT provider_id, limit_id, ts, percent, resets_at FROM limit_history "
               "WHERE ts >= ? ORDER BY provider_id, limit_id, ts");
    lq.addBindValue(fromEpoch);
    if (lq.exec()) {
        struct Series {
            QVector<QPair<qint64, double>> points;
            QVector<qint64> resets;
            bool hasReset = false;
            qint64 reset = 0;
        };
        QMap<QString, Series> grouped;
        while (lq.next()) {
            const QString provider = lq.value(0).toString();
            const QString limit = lq.value(1).toString();
            if (lq.value(3).isNull())
                continue;
            const QString key = provider + "\x1f" + limit;
            Series &s = grouped[key];
            s.points.append({lq.value(2).toLongLong(), lq.value(3).toDouble()});
            if (!lq.value(4).isNull()) {
                const qint64 r = lq.value(4).toLongLong();
                s.hasReset = true;
                s.reset = r;
                if (!s.resets.contains(r))
                    s.resets.append(r);
            }
        }
        for (auto it = grouped.begin(); it != grouped.end(); ++it) {
            const QStringList parts = it.key().split('\x1f');
            const Series &s = it.value();
            if (s.points.isEmpty())
                continue;
            QJsonArray pts;
            // Downsample to at most 120 points, always keeping the freshest sample.
            const int n = s.points.size();
            const int step = qMax(1, (n + 119) / 120);
            int lastAppended = -1;
            for (int i = 0; i < n; i += step) {
                pts.append(QJsonObject{{"ts", double(s.points.at(i).first)},
                                       {"percent", s.points.at(i).second}});
                lastAppended = i;
            }
            if (lastAppended != n - 1) {
                pts.append(QJsonObject{{"ts", double(s.points.at(n - 1).first)},
                                       {"percent", s.points.at(n - 1).second}});
            }
            limitSeries.append(QJsonObject{{"provider", parts.value(0)}, {"limit", parts.value(1)}, {"points", pts}});

            // Projection using points from the current reset period only. The upcoming reset
            // timestamp is stored with every sample; the previous distinct reset boundary (if
            // any) marks where the current period started. Small differences are treated as
            // the same rolling boundary rather than a real period change.
            qint64 periodStart = std::numeric_limits<qint64>::min();
            if (s.hasReset) {
                for (qint64 r : s.resets) {
                    if (r < s.reset && s.reset - r > 300 && r > periodStart)
                        periodStart = r;
                }
            }
            QVector<QPair<qint64, double>> cur;
            for (const auto &pt : s.points) {
                if (s.hasReset && (pt.first > s.reset || pt.first < periodStart))
                    continue;
                cur.append(pt);
            }
            if (cur.size() >= 2) {
                const qint64 t0 = cur.first().first;
                const qint64 t1 = cur.last().first;
                const double p0 = cur.first().second;
                const double p1 = cur.last().second;
                const double lastPct = s.points.last().second;
                if (t1 - t0 >= 300 && p1 - p0 > 1.0 && lastPct < 100.0) {
                    const double rate = (p1 - p0) / double(t1 - t0); // percent per second
                    const double remaining = 100.0 - lastPct;
                    const qint64 eta = t1 + qint64(remaining / rate);
                    if (!s.hasReset || eta < s.reset) {
                        forecasts.append(QJsonObject{
                            {"provider", parts.value(0)},
                            {"limit", parts.value(1)},
                            {"percent", lastPct},
                            {"estimatedExhaustionAt", QDateTime::fromSecsSinceEpoch(eta, QTimeZone::UTC).toString(Qt::ISODate)},
                            {"estimated", true},
                        });
                    }
                }
            }
        }
    }

    result.insert("daily", dailyArr);
    result.insert("providers", providerArr);
    result.insert("models", modelArr);
    result.insert("limits", limitSeries);
    result.insert("forecast", forecasts);
    return result;
}

bool HistoryStore::wasNotificationSent(const QString &key) const
{
    QMutexLocker lock(&m_mutex);
    if (!m_open)
        return false;
    QSqlQuery q(m_db);
    q.prepare("SELECT 1 FROM notifications WHERE key = ? LIMIT 1");
    q.addBindValue(key);
    if (!q.exec())
        return false;
    return q.next();
}

void HistoryStore::markNotificationSent(const QString &key)
{
    QMutexLocker lock(&m_mutex);
    if (!m_open || m_readOnly)
        return;
    QSqlQuery q(m_db);
    q.prepare("INSERT OR REPLACE INTO notifications(key, sent_at) VALUES(?, ?)");
    q.addBindValue(key);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.exec();
}

void HistoryStore::clearNotificationSent()
{
    QMutexLocker lock(&m_mutex);
    if (!m_open || m_readOnly)
        return;
    QSqlQuery q(m_db);
    q.exec("DELETE FROM notifications");
}

bool HistoryStore::exportHistory(const QString &filePath, int days, QString *error) const
{
    const QJsonObject data = historyStats(days);
    QFile f(filePath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(data).toJson(QJsonDocument::Indented));
    return true;
}

} // namespace aium
