#pragma once

#include "core/model.h"

#include <QObject>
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

class NotificationEngine {
public:
    explicit NotificationEngine(HistoryStore *store = nullptr);
    QVector<NotificationEvent> evaluate(const ProviderSnapshot &snap, const ProviderConfig &cfg,
                                        const AppSettings &settings, const ProviderSnapshot *previous);
    void resetDedupe();

private:
    HistoryStore *m_store = nullptr;
};

class NotificationSender : public QObject {
    Q_OBJECT
public:
    explicit NotificationSender(QObject *parent = nullptr);
    bool send(const NotificationEvent &event);
    static bool dbusAvailable();
};

} // namespace aium
