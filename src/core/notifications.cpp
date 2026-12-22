#include "core/notifications.h"
#include "core/historystore.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDate>

namespace aium {

NotificationEngine::NotificationEngine(HistoryStore *store) : m_store(store) {}

void NotificationEngine::resetDedupe()
{
    if (m_store)
        m_store->clearNotificationSent();
}

QVector<NotificationEvent> NotificationEngine::evaluate(const ProviderSnapshot &snap, const ProviderConfig &cfg,
                                                        const AppSettings &settings, const ProviderSnapshot *previous)
{
    QVector<NotificationEvent> out;
    if (!settings.notificationsEnabled)
        return out;
    const QJsonObject n = cfg.notifications;
    if (!n.value("enabled").toBool(true))
        return out;
    const bool wantThresholds = n.value("thresholds").toBool(true);
    const bool wantResets = n.value("resets").toBool(true);
    const bool wantRenewals = n.value("renewals").toBool(true);
    const bool wantLowBalance = n.value("lowBalance").toBool(true);
    const bool wantAuth = n.value("auth").toBool(true);
    const double warnPct = n.value("warnPercent").toDouble(80.0);
    const double critPct = n.value("criticalPercent").toDouble(95.0);
    const double budgetPct = n.value("budgetPercent").toDouble(80.0);
    const QString providerName = snap.name.isEmpty() ? snap.id : snap.name;

    auto emitOnce = [&](const QString &key, const QString &kind, const QString &title, const QString &body) {
        if (m_store && m_store->wasNotificationSent(key))
            return;
        if (m_store)
            m_store->markNotificationSent(key);
        out.append(NotificationEvent{key, snap.id, kind, title, body});
    };

    auto resetEpoch = [](const LimitInfo &l) -> qint64 {
        return l.resetsAt.isValid() ? l.resetsAt.toSecsSinceEpoch() : 0;
    };

    for (const auto &l : snap.limits) {
        if (l.hidden || !l.hasPercent)
            continue;
        const qint64 re = resetEpoch(l);
        const QString limitName = limitDisplayName(l);
        const QString scopeTag = l.scope == "budget" ? "budget" : "limit";
        const double threshold = l.scope == "budget" ? budgetPct : warnPct;
        const double criticalThreshold = l.scope == "budget" ? 100.0 : critPct;
        if (wantThresholds) {
            if (l.percent >= 100.0) {
                emitOnce(QStringLiteral("exhausted:%1:%2:%3").arg(snap.id, l.id).arg(re),
                         "exhausted", QStringLiteral("%1 limit exhausted").arg(providerName),
                         QStringLiteral("%1 is at %2%%.").arg(limitName).arg(l.percent, 0, 'f', 0));
            } else if (l.percent >= criticalThreshold) {
                emitOnce(QStringLiteral("critical:%1:%2:%3").arg(snap.id, l.id).arg(re),
                         threshold >= 95 ? "threshold" : "budget",
                         QStringLiteral("%1 at %2%").arg(providerName).arg(l.percent, 0, 'f', 0),
                         QStringLiteral("%1 has reached %2%.").arg(limitName).arg(l.percent, 0, 'f', 0));
            } else if (l.percent >= threshold) {
                emitOnce(QStringLiteral("%1:%2:%3:%4").arg(scopeTag, snap.id, l.id).arg(re),
                         l.scope == "budget" ? "budget" : "threshold",
                         QStringLiteral("%1 at %2%").arg(providerName).arg(l.percent, 0, 'f', 0),
                         QStringLiteral("%1 is at %2%.").arg(limitName).arg(l.percent, 0, 'f', 0));
            }
        }
        if (wantResets && previous) {
            for (const auto &pl : previous->limits) {
                if (pl.id != l.id)
                    continue;
                if (pl.resetsAt.isValid() && l.resetsAt.isValid()
                    && pl.resetsAt != l.resetsAt && pl.hasPercent && pl.percent >= 80.0) {
                    emitOnce(QStringLiteral("reset:%1:%2:%3").arg(snap.id, l.id).arg(l.resetsAt.toSecsSinceEpoch()),
                             "reset", QStringLiteral("%1 limit reset").arg(providerName),
                             QStringLiteral("%1 was reset (now at %2%).").arg(limitName).arg(l.percent, 0, 'f', 0));
                }
            }
        }
    }

    if (wantLowBalance && snap.hasBalance && cfg.lowBalanceThreshold > 0
        && snap.balanceAmount <= cfg.lowBalanceThreshold) {
        const QString day = QDate::currentDate().toString(Qt::ISODate);
        emitOnce(QStringLiteral("balance:%1:%2").arg(snap.id, day), "low_balance",
                 QStringLiteral("%1 balance is low").arg(providerName),
                 QStringLiteral("Remaining balance: %1 %2 (threshold %3).")
                     .arg(snap.balanceAmount, 0, 'f', 2).arg(snap.balanceCurrency)
                     .arg(cfg.lowBalanceThreshold, 0, 'f', 2));
    }

    if (wantRenewals && snap.subscription.renewsAt.isValid()) {
        const qint64 secs = QDateTime::currentDateTimeUtc().secsTo(snap.subscription.renewsAt);
        if (secs >= 0 && secs <= 3 * 86400) {
            emitOnce(QStringLiteral("renewal:%1:%2").arg(snap.id, snap.subscription.renewsAt.toUTC().toString(Qt::ISODate)),
                     "renewal", QStringLiteral("%1 subscription renews soon").arg(providerName),
                     QStringLiteral("%1 renews on %2.")
                         .arg(snap.subscription.name.isEmpty() ? providerName : snap.subscription.name,
                              snap.subscription.renewsAt.toLocalTime().toString("yyyy-MM-dd HH:mm")));
        }
    }

    if (wantAuth && previous
        && (previous->authStatus == "authorized")
        && (snap.authStatus == "unauthorized" || snap.authStatus == "expired")) {
        emitOnce(QStringLiteral("auth:%1:%2").arg(snap.id, QDate::currentDate().toString(Qt::ISODate)),
                 "auth", QStringLiteral("%1 authorization lost").arg(providerName),
                 QStringLiteral("Re-authenticate %1 to resume monitoring.").arg(providerName));
    }
    return out;
}

NotificationSender::NotificationSender(QObject *parent) : QObject(parent) {}

bool NotificationSender::dbusAvailable()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    return bus.interface()->isServiceRegistered("org.freedesktop.Notifications");
}

bool NotificationSender::send(const NotificationEvent &event)
{
    if (!dbusAvailable())
        return false;
    QDBusMessage msg = QDBusMessage::createMethodCall(
        "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
        "org.freedesktop.Notifications", "Notify");
    QVariantList actions;
    QVariantMap hints;
    hints.insert("desktop-entry", "ai-usage-monitor");
    msg << QStringLiteral("AI Usage Monitor") << uint(0) << QStringLiteral("ai-usage-monitor")
        << event.title << event.body << actions << hints << int(8000);
    const QDBusMessage reply = QDBusConnection::sessionBus().call(msg, QDBus::NoBlock);
    return reply.type() != QDBusMessage::ErrorMessage;
}

} // namespace aium
