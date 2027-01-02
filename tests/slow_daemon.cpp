#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusError>
#include <QThread>
#include <QTimer>
#include <cstdio>

// Minimal D-Bus daemon used by regression tests to simulate a slow or hung
// service. Every exported slot sleeps for the configured delay before replying
// so tests can prove the GUI-thread calls return immediately and results arrive
// asynchronously through signals.
class SlowDaemon : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.atom66.AIUsageMonitor")
public:
    explicit SlowDaemon(int delayMs, bool errorMethods, const QString &language = QStringLiteral("en"),
                        const QString &theme = QStringLiteral("dark"), QObject *parent = nullptr)
        : QObject(parent), m_delayMs(delayMs), m_errorMethods(errorMethods),
          m_language(language), m_theme(theme)
    {
    }

public slots:
    QString snapshotJson() const
    {
        wait();
        return QStringLiteral("{\"settings\":{\"language\":\"%1\",\"theme\":\"%2\"},\"providers\":[],\"slowDaemon\":true}")
            .arg(m_language, m_theme);
    }
    QString appletJson() const
    {
        wait();
        return QStringLiteral("{\"slowDaemon\":true}");
    }
    QString refreshAll()
    {
        wait();
        return QStringLiteral("started");
    }
    QString refreshProvider(const QString &)
    {
        wait();
        return m_errorMethods ? QStringLiteral("ERROR: simulated failure") : QStringLiteral("started");
    }
    QString historyJson(int) const
    {
        wait();
        if (m_errorMethods)
            return QStringLiteral("ERROR: simulated history failure");
        return QStringLiteral("{\"daily\":[{\"date\":\"2026-12-01\",\"inputTokens\":10,\"outputTokens\":5,"
                              "\"cost\":0.5,\"currency\":\"USD\"}],\"slowDaemon\":true}");
    }
    QString subscriptionsJson() const
    {
        wait();
        return QStringLiteral("{}");
    }
    QString diagnosticsJson() const
    {
        wait();
        if (m_errorMethods)
            return QStringLiteral("ERROR: simulated diagnostics failure");
        return QStringLiteral("{\"version\":\"0.0.0\",\"slowDaemon\":true}");
    }
    QString setupInfoJson() const
    {
        wait();
        return QStringLiteral("{\"slowDaemon\":true}");
    }
    QString useExistingAuth(const QString &)
    {
        wait();
        return m_errorMethods ? QStringLiteral("ERROR: simulated auth failure") : QStringLiteral("OK: simulated");
    }
    QString settingsJson() const
    {
        wait();
        return QStringLiteral("{\"providers\":[]}");
    }
    QString setSettingsJson(const QString &)
    {
        wait();
        return m_errorMethods ? QStringLiteral("ERROR: simulated settings failure") : QStringLiteral("OK");
    }
    QString setSecret(const QString &, const QString &)
    {
        wait();
        return m_errorMethods ? QStringLiteral("ERROR: simulated secret failure") : QStringLiteral("stored");
    }
    QString setCodexAuth(const QString &, const QString &)
    {
        wait();
        return m_errorMethods ? QStringLiteral("ERROR: simulated codex auth failure") : QStringLiteral("stored");
    }
    QString disconnectProvider(const QString &)
    {
        wait();
        return m_errorMethods ? QStringLiteral("ERROR: simulated disconnect failure") : QStringLiteral("OK");
    }
    QString clearSecret(const QString &)
    {
        wait();
        return m_errorMethods ? QStringLiteral("ERROR: simulated clear failure") : QStringLiteral("OK");
    }
    QString addProvider(const QString &)
    {
        wait();
        return m_errorMethods ? QStringLiteral("ERROR: simulated add failure") : QStringLiteral("slow-provider");
    }
    QString removeProvider(const QString &)
    {
        wait();
        return m_errorMethods ? QStringLiteral("ERROR: simulated remove failure") : QStringLiteral("OK");
    }
    QString exportHistory(int, const QString &path)
    {
        wait();
        return m_errorMethods ? QStringLiteral("ERROR: simulated export failure")
                              : QStringLiteral("OK: ") + path;
    }

signals:
    void snapshotChanged();

private:
    void wait() const
    {
        if (m_delayMs > 0)
            QThread::msleep(static_cast<unsigned long>(m_delayMs));
    }
    int m_delayMs = 0;
    bool m_errorMethods = false;
    QString m_language = QStringLiteral("en");
    QString m_theme = QStringLiteral("dark");
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int delayMs = 300;
    bool errorMethods = false;
    QString language = QStringLiteral("en");
    QString theme = QStringLiteral("dark");
    for (int i = 1; i < argc; ++i) {
        if (QString::fromLocal8Bit(argv[i]) == QLatin1String("--error-methods"))
            errorMethods = true;
        else if (i + 1 < argc && QString::fromLocal8Bit(argv[i]) == QLatin1String("--delay-ms"))
            delayMs = QString::fromLocal8Bit(argv[++i]).toInt();
        else if (i + 1 < argc && QString::fromLocal8Bit(argv[i]) == QLatin1String("--language"))
            language = QString::fromLocal8Bit(argv[++i]);
        else if (i + 1 < argc && QString::fromLocal8Bit(argv[i]) == QLatin1String("--theme"))
            theme = QString::fromLocal8Bit(argv[++i]);
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        std::fprintf(stderr, "slow-daemon: no session bus: %s\n", qPrintable(bus.lastError().message()));
        return 1;
    }
    if (!bus.registerService(QStringLiteral("io.github.atom66.AIUsageMonitor"))) {
        std::fprintf(stderr, "slow-daemon: cannot register service: %s\n", qPrintable(bus.lastError().message()));
        return 1;
    }
    SlowDaemon service(delayMs, errorMethods, language, theme);
    if (!bus.registerObject(QStringLiteral("/io/github/atom66/AIUsageMonitor"), &service,
                            QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals)) {
        std::fprintf(stderr, "slow-daemon: cannot register object\n");
        return 1;
    }
    std::fprintf(stdout, "READY\n");
    std::fflush(stdout);
    return app.exec();
}

#include "slow_daemon.moc"
