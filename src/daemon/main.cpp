#include "core/monitor.h"
#include "core/settings.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <csignal>

using namespace aium;

namespace {
volatile std::sig_atomic_t g_quit = 0;
void handleSignal(int) { g_quit = 1; }
} // namespace

class MonitorService : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.atom66.AIUsageMonitor")
public:
    explicit MonitorService(Monitor *monitor, QObject *parent = nullptr)
        : QObject(parent), m_monitor(monitor)
    {
    }

public slots:
    QString snapshotJson() const { return m_monitor->snapshotJsonString(); }
    QString appletJson() const { return m_monitor->appletJsonString(); }
    QString refreshAll()
    {
        m_monitor->refreshAll(true);
        return QStringLiteral("started");
    }
    QString refreshProvider(const QString &id) { return m_monitor->refreshProvider(id, true); }
    QString historyJson(int days) const
    {
        return QString::fromUtf8(QJsonDocument(m_monitor->historyStats(days)).toJson(QJsonDocument::Indented));
    }
    QString subscriptionsJson() const
    {
        return QString::fromUtf8(QJsonDocument(m_monitor->subscriptionsView()).toJson(QJsonDocument::Indented));
    }
    QString diagnosticsJson() const
    {
        return QString::fromUtf8(QJsonDocument(m_monitor->diagnostics()).toJson(QJsonDocument::Indented));
    }
    QString setupInfoJson() const
    {
        return QString::fromUtf8(QJsonDocument(m_monitor->setupInfo()).toJson(QJsonDocument::Compact));
    }
    QString useExistingAuth(const QString &providerId)
    {
        QString error;
        const QString detail = m_monitor->useExistingAuth(providerId, &error);
        if (detail.isEmpty())
            return QStringLiteral("ERROR: ") + error;
        return QStringLiteral("OK: ") + detail;
    }
    QString settingsJson() const
    {
        return QString::fromUtf8(QJsonDocument(m_monitor->settings().toJson()).toJson(QJsonDocument::Indented));
    }
    QString setSettingsJson(const QString &json)
    {
        const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
        if (!doc.isObject())
            return QStringLiteral("ERROR: invalid settings JSON");
        QString error;
        if (!m_monitor->updateSettings(doc.object(), &error))
            return QStringLiteral("ERROR: ") + error;
        return QStringLiteral("OK");
    }
    QString setSecret(const QString &providerId, const QString &secret)
    {
        QString error;
        const QString result = m_monitor->setProviderSecret(providerId, secret, &error);
        if (result == "stored")
            return result;
        return QStringLiteral("ERROR: ") + error;
    }
    QString setCodexAuth(const QString &providerId, const QString &authJson)
    {
        QString error;
        const QString result = m_monitor->setCodexAuth(providerId, authJson, &error);
        if (result == "stored")
            return result;
        return QStringLiteral("ERROR: ") + error;
    }
    QString disconnectProvider(const QString &providerId)
    {
        QString error;
        if (!m_monitor->disconnectProvider(providerId, &error))
            return QStringLiteral("ERROR: ") + error;
        return QStringLiteral("OK");
    }
    QString clearSecret(const QString &providerId)
    {
        QString error;
        if (!m_monitor->removeProviderSecret(providerId, &error))
            return QStringLiteral("ERROR: ") + (error.isEmpty() ? QStringLiteral("could not clear key") : error);
        return QStringLiteral("OK");
    }
    QString addProvider(const QString &type)
    {
        QString error;
        const QString id = m_monitor->addProvider(type, &error);
        if (id.isEmpty())
            return QStringLiteral("ERROR: ") + error;
        return id;
    }
    QString removeProvider(const QString &id)
    {
        return m_monitor->removeProvider(id) ? QStringLiteral("OK") : QStringLiteral("ERROR: cannot remove provider");
    }
    QString exportHistory(int days, const QString &path)
    {
        QString error;
        if (!m_monitor->exportHistory(path, days, &error))
            return QStringLiteral("ERROR: ") + error;
        return QStringLiteral("OK: ") + path;
    }
    void quit() { QCoreApplication::quit(); }

signals:
    void snapshotChanged();
    void notification(const QString &title, const QString &body, const QString &key);

private:
    Monitor *m_monitor;
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName("Atom-66");
    QCoreApplication::setApplicationName("ai-usage-monitor");
    QCoreApplication::setApplicationVersion(QStringLiteral(AIUM_VERSION));

    std::signal(SIGINT, handleSignal);
    std::signal(SIGTERM, handleSignal);

    Monitor monitor;
    QString error;
    if (!monitor.initialize(&error)) {
        qCritical("aium-daemon: failed to initialize: %s", qPrintable(error));
        return 1;
    }

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        qCritical("aium-daemon: no session D-Bus: %s", qPrintable(bus.lastError().message()));
        return 1;
    }
    if (!bus.registerService("io.github.atom66.AIUsageMonitor")) {
        // Another instance is running (common with D-Bus activation races).
        qInfo("aium-daemon: service already registered (%s)", qPrintable(bus.lastError().message()));
        return 0;
    }
    MonitorService service(&monitor);
    if (!bus.registerObject("/io/github/atom66/AIUsageMonitor", &service,
                            QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals)) {
        qCritical("aium-daemon: cannot register D-Bus object");
        return 1;
    }
    QObject::connect(&monitor, &Monitor::snapshotChanged, &service, &MonitorService::snapshotChanged);
    QObject::connect(&monitor, &Monitor::notification, &service, &MonitorService::notification);

    QTimer quitTimer;
    quitTimer.setInterval(500);
    QObject::connect(&quitTimer, &QTimer::timeout, &app, []() {
        if (g_quit)
            QCoreApplication::quit();
    });
    quitTimer.start();

    monitor.start();
    return app.exec();
}

#include "main.moc"
