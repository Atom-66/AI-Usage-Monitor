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
    if (!m_open)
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
    if (!m_open)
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
    QVector<DailyPoint> points = snap.daily;
    if (points.isEmpty() && snap.hasTokens && !snap.models.isEmpty()) {
        for (const auto &m : snap.models) {
            DailyPoint d;
            d.date = QDate::currentDate();
            d.model = m.model;
            d.inputTokens = m.inputTokens;
            d.outputTokens = m.outputTokens;
            d.requests = m.requests;
            d.cost = m.cost;
            d.currency = m.currency;
            points.append(d);
        }
    }
    for (const auto &d : points) {
        if (!d.date.isValid())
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
    if (!m_open)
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
    const qint64 fromEpoch = QDateTime(fromDate, QTime(0, 0), Qt::UTC).toSecsSinceEpoch();

    QSqlQuery dq(m_db);
    dq.prepare("SELECT day, SUM(input_tokens), SUM(output_tokens), SUM(requests), SUM(cost) "
               "FROM daily_usage WHERE day >= ? GROUP BY day ORDER BY day");
    dq.addBindValue(fromDate.toString(Qt::ISODate));
    if (dq.exec()) {
        while (dq.next()) {
            dailyArr.append(QJsonObject{{"date", dq.value(0).toString()},
                                        {"inputTokens", double(dq.value(1).toLongLong())},
                                        {"outputTokens", double(dq.value(2).toLongLong())},
                                        {"requests", double(dq.value(3).toLongLong())},
                                        {"cost", dq.value(4).toDouble()}});
        }
    }

    QSqlQuery pq(m_db);
    pq.prepare("SELECT provider_id, SUM(input_tokens), SUM(output_tokens), SUM(requests), SUM(cost) "
               "FROM daily_usage WHERE day >= ? GROUP BY provider_id ORDER BY SUM(cost) DESC");
    pq.addBindValue(fromDate.toString(Qt::ISODate));
    if (pq.exec()) {
        while (pq.next()) {
            providerArr.append(QJsonObject{{"provider", pq.value(0).toString()},
                                           {"inputTokens", double(pq.value(1).toLongLong())},
                                           {"outputTokens", double(pq.value(2).toLongLong())},
                                           {"requests", double(pq.value(3).toLongLong())},
                                           {"cost", pq.value(4).toDouble()}});
        }
    }

    QSqlQuery mq(m_db);
    mq.prepare("SELECT model, SUM(input_tokens), SUM(output_tokens), SUM(cost) "
               "FROM daily_usage WHERE day >= ? GROUP BY model ORDER BY SUM(input_tokens)+SUM(output_tokens) DESC LIMIT 30");
    mq.addBindValue(fromDate.toString(Qt::ISODate));
    if (mq.exec()) {
        while (mq.next()) {
            modelArr.append(QJsonObject{{"model", mq.value(0).toString()},
                                        {"inputTokens", double(mq.value(1).toLongLong())},
                                        {"outputTokens", double(mq.value(2).toLongLong())},
                                        {"cost", mq.value(3).toDouble()}});
        }
    }

    // Limit history + projections (clearly labelled estimates).
    QSqlQuery lq(m_db);
    lq.prepare("SELECT provider_id, limit_id, ts, percent, resets_at FROM limit_history "
               "WHERE ts >= ? ORDER BY provider_id, limit_id, ts");
    lq.addBindValue(fromEpoch);
    if (lq.exec()) {
        struct Series { QVector<QPair<qint64, double>> points; bool hasReset = false; qint64 reset = 0; };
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
                s.hasReset = true;
                s.reset = lq.value(4).toLongLong();
            }
        }
        for (auto it = grouped.begin(); it != grouped.end(); ++it) {
            const QStringList parts = it.key().split('\x1f');
            const Series &s = it.value();
            if (s.points.isEmpty())
                continue;
            QJsonArray pts;
            // Downsample to at most 120 points.
            const int step = qMax(1, int(s.points.size()) / 120);
            for (int i = 0; i < s.points.size(); i += step) {
                pts.append(QJsonObject{{"ts", double(s.points.at(i).first)},
                                       {"percent", s.points.at(i).second}});
            }
            limitSeries.append(QJsonObject{{"provider", parts.value(0)}, {"limit", parts.value(1)}, {"points", pts}});

            // Projection using points from the current reset period only.
            QVector<QPair<qint64, double>> cur;
            for (const auto &pt : s.points) {
                if (!s.hasReset || pt.first >= s.reset - 8 * 3600)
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
                            {"estimatedExhaustionAt", QDateTime::fromSecsSinceEpoch(eta, Qt::UTC).toString(Qt::ISODate)},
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
    if (!m_open)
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
    if (!m_open)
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
