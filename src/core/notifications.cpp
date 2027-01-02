#include "core/notifications.h"
#include "core/historystore.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDate>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

static void aiumInitCoreResources()
{
    Q_INIT_RESOURCE(core_i18n);
}

namespace aium {

namespace {

const QHash<QString, QString> &translationCatalog(const QString &language)
{
    static QHash<QString, QHash<QString, QString>> cache;
    const QString lang = language.startsWith(QLatin1String("pl"), Qt::CaseInsensitive)
                             ? QStringLiteral("pl")
                             : QStringLiteral("en");
    auto it = cache.find(lang);
    if (it != cache.end())
        return it.value();
    QHash<QString, QString> catalog;
    static bool resourcesReady = false;
    if (!resourcesReady) {
        aiumInitCoreResources();
        resourcesReady = true;
    }
    QFile file(QStringLiteral(":/aium-i18n/%1.json").arg(lang));
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject obj = QJsonDocument::fromJson(file.readAll()).object();
        for (auto it2 = obj.constBegin(); it2 != obj.constEnd(); ++it2)
            catalog.insert(it2.key(), it2.value().toString());
    }
    return cache.insert(lang, catalog).value();
}

QString applyArgs(QString text, const QStringList &args)
{
    const int count = qMin(args.size(), 9);
    for (int i = count - 1; i >= 0; --i) {
        const QString placeholder = QStringLiteral("%") + QString::number(i + 1);
        text.replace(placeholder, args.at(i));
    }
    return text;
}

} // namespace

QString notificationText(const QString &language, const QString &key, const QStringList &args)
{
    const QHash<QString, QString> &catalog = translationCatalog(language);
    QString text = catalog.value(key);
    if (text.isEmpty() && !language.startsWith(QLatin1String("en"), Qt::CaseInsensitive)) {
        const QHash<QString, QString> &fallback = translationCatalog(QStringLiteral("en"));
        text = fallback.value(key);
    }
    if (text.isEmpty())
        text = key;
    return applyArgs(text, args);
}

NotificationEngine::NotificationEngine(HistoryStore *store) : m_store(store) {}

void NotificationEngine::resetDedupe()
{
    if (m_store)
        m_store->clearNotificationSent();
}

void NotificationEngine::confirmSent(const NotificationEvent &event)
{
    confirmSent(event.key);
}

void NotificationEngine::confirmSent(const QString &key)
{
    if (m_store && !key.isEmpty())
        m_store->markNotificationSent(key);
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
    const QString lang = settings.language;
    const QString dateFormat = notificationText(lang, QStringLiteral("notifDateFormat"));

    QSet<QString> batchKeys;
    auto emitOnce = [&](const QString &key, const QString &kind, const QString &title, const QString &body) {
        if (batchKeys.contains(key))
            return;
        if (m_store && m_store->wasNotificationSent(key))
            return;
        batchKeys.insert(key);
        out.append(NotificationEvent{key, snap.id, kind, title, body});
    };
    auto percentText = [&](double pct) {
        return notificationText(lang, QStringLiteral("notifPercentFormat"),
                                {QString::number(pct, 'f', 0)});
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
                         "exhausted",
                         notificationText(lang, QStringLiteral("notifExhaustedTitle"), {providerName}),
                         notificationText(lang, QStringLiteral("notifExhaustedBody"), {limitName, percentText(l.percent)}));
            } else if (l.percent >= criticalThreshold) {
                emitOnce(QStringLiteral("critical:%1:%2:%3").arg(snap.id, l.id).arg(re),
                         threshold >= 95 ? "threshold" : "budget",
                         notificationText(lang, QStringLiteral("notifCriticalTitle"), {providerName, percentText(l.percent)}),
                         notificationText(lang, QStringLiteral("notifCriticalBody"), {limitName, percentText(l.percent)}));
            } else if (l.percent >= threshold) {
                emitOnce(QStringLiteral("%1:%2:%3:%4").arg(scopeTag, snap.id, l.id).arg(re),
                         l.scope == "budget" ? "budget" : "threshold",
                         notificationText(lang, QStringLiteral("notifThresholdTitle"), {providerName, percentText(l.percent)}),
                         notificationText(lang, QStringLiteral("notifThresholdBody"), {limitName, percentText(l.percent)}));
            }
        }
        if (wantResets && previous) {
            for (const auto &pl : previous->limits) {
                if (pl.id != l.id)
                    continue;
                if (pl.resetsAt.isValid() && l.resetsAt.isValid()
                    && pl.resetsAt != l.resetsAt && pl.hasPercent && pl.percent >= 80.0) {
                    emitOnce(QStringLiteral("reset:%1:%2:%3").arg(snap.id, l.id).arg(l.resetsAt.toSecsSinceEpoch()),
                             "reset",
                             notificationText(lang, QStringLiteral("notifResetTitle"), {providerName}),
                             notificationText(lang, QStringLiteral("notifResetBody"), {limitName, percentText(l.percent)}));
                }
            }
        }
    }

    if (wantLowBalance && snap.hasBalance && cfg.lowBalanceThreshold > 0
        && snap.balanceAmount <= cfg.lowBalanceThreshold) {
        const QString day = QDate::currentDate().toString(Qt::ISODate);
        emitOnce(QStringLiteral("balance:%1:%2").arg(snap.id, day), "low_balance",
                 notificationText(lang, QStringLiteral("notifLowBalanceTitle"), {providerName}),
                 notificationText(lang, QStringLiteral("notifLowBalanceBody"),
                                  {QString::number(snap.balanceAmount, 'f', 2), snap.balanceCurrency,
                                   QString::number(cfg.lowBalanceThreshold, 'f', 2)}));
    }

    if (wantRenewals && snap.subscription.renewsAt.isValid()) {
        const qint64 secs = QDateTime::currentDateTimeUtc().secsTo(snap.subscription.renewsAt);
        if (secs >= 0 && secs <= 3 * 86400) {
            // Calendar date formatted in UTC: manual subscription dates are stored as noon UTC
            // and must read as the same day in every timezone.
            const QString renewsAt = snap.subscription.renewsAt.toUTC().toString(dateFormat);
            emitOnce(QStringLiteral("renewal:%1:%2").arg(snap.id, snap.subscription.renewsAt.toUTC().toString(Qt::ISODate)),
                     "renewal",
                     notificationText(lang, QStringLiteral("notifRenewalTitle"), {providerName}),
                     notificationText(lang, QStringLiteral("notifRenewalBody"),
                                      {snap.subscription.name.isEmpty() ? providerName : snap.subscription.name,
                                       renewsAt}));
        }
    }

    if (wantAuth && previous
        && (previous->authStatus == "authorized")
        && (snap.authStatus == "unauthorized" || snap.authStatus == "expired")) {
        emitOnce(QStringLiteral("auth:%1:%2").arg(snap.id, QDate::currentDate().toString(Qt::ISODate)),
                 "auth",
                 notificationText(lang, QStringLiteral("notifAuthTitle"), {providerName}),
                 notificationText(lang, QStringLiteral("notifAuthBody"), {providerName}));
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
    m_lastError.clear();
    if (!dbusAvailable()) {
        m_lastError = QStringLiteral("notification daemon (org.freedesktop.Notifications) is not running");
        return false;
    }
    QDBusMessage msg = QDBusMessage::createMethodCall(
        "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
        "org.freedesktop.Notifications", "Notify");
    QVariantList actions;
    QVariantMap hints;
    hints.insert("desktop-entry", "ai-usage-monitor");
    msg << QStringLiteral("AI Usage Monitor") << uint(0) << QStringLiteral("ai-usage-monitor")
        << event.title << event.body << actions << hints << int(8000);
    // Synchronous call with a bounded timeout so the delivery result is actually
    // known: the dedupe entry may only be written once the daemon accepted the alert.
    const QDBusMessage reply = QDBusConnection::sessionBus().call(msg, QDBus::Block, 2000);
    if (reply.type() != QDBusMessage::ReplyMessage) {
        m_lastError = reply.type() == QDBusMessage::ErrorMessage
                          ? reply.errorMessage()
                          : QStringLiteral("notification D-Bus call timed out or was rejected");
        return false;
    }
    return true;
}

} // namespace aium
