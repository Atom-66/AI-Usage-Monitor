#pragma once

#include "core/model.h"

#include <QJsonObject>
#include <QMutex>
#include <QSqlDatabase>
#include <QString>

namespace aium {

/**
 * SQLite history + snapshot cache + notification dedup store.
 * Lives under ~/.local/share/ai-usage-monitor/history.db.
 */
class HistoryStore {
public:
    explicit HistoryStore(const QString &path = QString());
    ~HistoryStore();

    bool open(QString *error = nullptr);
    bool isOpen() const { return m_open; }
    QString path() const { return m_path; }

    void saveSnapshotCache(const QJsonObject &snapshot);
    QJsonObject loadSnapshotCache() const;

    void recordSnapshot(const ProviderSnapshot &snap);
    void prune(int retentionDays);

    QJsonObject historyStats(int days) const;

    bool wasNotificationSent(const QString &key) const;
    void markNotificationSent(const QString &key);
    void clearNotificationSent();

    bool exportHistory(const QString &filePath, int days, QString *error = nullptr) const;

private:
    bool ensureSchema(QString *error);
    QString m_path;
    QSqlDatabase m_db;
    bool m_open = false;
    mutable QMutex m_mutex;
};

} // namespace aium
