#pragma once

#include "core/model.h"

#include <QObject>
#include <QStringList>
#include <QVector>

namespace aium {

class HistoryStore;

struct NotificationEvent {
    QString key;
    QString providerId;
    QString kind;   // threshold | exhausted | reset | renewal | low_balance | budget | auth
    QString title;
    QString body;
};

// Looks up a notification text key from the embedded i18n/<lang>.json catalog.
// Unknown languages fall back to English; missing keys fall back to the key itself.
QString notificationText(const QString &language, const QString &key, const QStringList &args = {});

class NotificationEngine {
public:
    explicit NotificationEngine(HistoryStore *store = nullptr);
    // Detects event candidates and skips keys already confirmed as delivered.
    // Never writes the dedupe table by itself: the caller confirms delivery with
    // confirmSent() only after the notification was actually sent.
    QVector<NotificationEvent> evaluate(const ProviderSnapshot &snap, const ProviderConfig &cfg,
                                        const AppSettings &settings, const ProviderSnapshot *previous);
    // Records a delivered notification so it is not emitted again.
    void confirmSent(const NotificationEvent &event);
    void confirmSent(const QString &key);
    void resetDedupe();

private:
    HistoryStore *m_store = nullptr;
};

class NotificationSender : public QObject {
    Q_OBJECT
public:
    explicit NotificationSender(QObject *parent = nullptr);
    virtual bool send(const NotificationEvent &event);
    static bool dbusAvailable();
    QString lastError() const { return m_lastError; }

protected:
    QString m_lastError;
};

} // namespace aium
