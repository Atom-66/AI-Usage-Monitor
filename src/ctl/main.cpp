#include "core/monitor.h"
#include "core/settings.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
#include <QTimer>

using namespace aium;

namespace {
QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

QString readCache()
{
    QFile f(SettingsStore::cacheDir() + "/snapshot.json");
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll());
}

QDBusInterface *daemonInterface()
{
    static QDBusInterface *iface = nullptr;
    if (!iface) {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.isConnected())
            return nullptr;
        iface = new QDBusInterface("io.github.atom66.AIUsageMonitor",
                                   "/io/github/atom66/AIUsageMonitor",
                                   "io.github.atom66.AIUsageMonitor", bus);
        if (!iface->isValid()) {
            delete iface;
            iface = nullptr;
        }
    }
    return iface;
}

QString callDaemon(const QString &method, const QVariantList &args = {}, int timeoutMs = 4000)
{
    QDBusInterface *iface = daemonInterface();
    if (!iface)
        return {};
    QDBusMessage msg = QDBusMessage::createMethodCall("io.github.atom66.AIUsageMonitor",
                                                      "/io/github/atom66/AIUsageMonitor",
                                                      "io.github.atom66.AIUsageMonitor", method);
    msg.setArguments(args);
    const QDBusMessage reply = QDBusConnection::sessionBus().call(msg, QDBus::Block, timeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return {};
    return reply.arguments().constFirst().toString();
}

int runDirect(Monitor &monitor, int waitSeconds = 25)
{
    QString error;
    if (!monitor.initialize(&error)) {
        out() << "ERROR: " << error << "\n";
        return 1;
    }
    monitor.setAutoStartProviders(true);
    monitor.refreshAll(false);
    QEventLoop loop;
    QTimer poll;
    QTimer timeout;
    poll.setInterval(200);
    timeout.setSingleShot(true);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&]() {
        if (!monitor.isBusy())
            loop.quit();
    });
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    poll.start();
    timeout.start(waitSeconds * 1000);
    loop.exec();
    return 0;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("aium-ctl");
    QCoreApplication::setApplicationVersion(QStringLiteral(AIUM_VERSION));

    QStringList args = app.arguments();
    args.removeFirst();
    if (args.isEmpty()) {
        out() << "Usage: aium-ctl <snapshot|applet-json|refresh|providers|diagnose|history|export|settings|setup-info|version> [options]\n";
        return 0;
    }
    const QString cmd = args.takeFirst();
    const bool direct = args.removeAll("--direct") > 0;
    const bool prettyJson = args.removeAll("--json") > 0;
    const bool noDirect = args.removeAll("--no-direct") > 0 || args.removeAll("--cached") > 0;
    Q_UNUSED(prettyJson);

    if (cmd == "version") {
        out() << AIUM_VERSION << "\n";
        return 0;
    }
    if (cmd == "applet-json") {
        // Fast path for the Plasma applet: only a short daemon query or the cache
        // file, never a blocking direct provider refresh/network fetch.
        QString json = callDaemon("appletJson", {}, 1200);
        if (json.isEmpty())
            json = readCache();
        if (json.isEmpty()) {
            out() << "{\"error\":\"no snapshot available\"}\n";
            return 1;
        }
        out() << json << "\n";
        return 0;
    }
    if (cmd == "snapshot") {
        QString json;
        if (direct) {
            Monitor m;
            if (runDirect(m) != 0)
                return 1;
            json = m.snapshotJsonString();
        } else {
            json = callDaemon("snapshotJson", {}, 1200);
            if (json.isEmpty())
                json = readCache();
            if (json.isEmpty() && !noDirect) {
                Monitor m;
                if (runDirect(m) == 0)
                    json = m.snapshotJsonString();
            }
        }
        if (json.isEmpty()) {
            out() << "{\"error\":\"no snapshot available\"}\n";
            return 1;
        }
        out() << json << "\n";
        return 0;
    }
    if (cmd == "refresh") {
        const QString providerId = args.value(0);
        if (direct) {
            Monitor m;
            if (runDirect(m) != 0)
                return 1;
            out() << m.snapshotJsonString() << "\n";
            return 0;
        }
        const QString res = providerId.isEmpty() ? callDaemon("refreshAll", {}, 1500)
                                                 : callDaemon("refreshProvider", {providerId}, 1000);
        if (res.isEmpty() && noDirect) {
            out() << "ERROR: daemon unavailable\n";
            return 1;
        }
        if (!res.isEmpty()) {
            out() << res << "\n";
            return 0;
        }
        Monitor m;
        if (runDirect(m) != 0)
            return 1;
        out() << m.snapshotJsonString() << "\n";
        return 0;
    }
    if (cmd == "providers") {
        Monitor m;
        QString err;
        m.initialize(&err);
        out() << QString::fromUtf8(QJsonDocument(m.providerTypesArray()).toJson(QJsonDocument::Indented)) << "\n";
        return 0;
    }
    if (cmd == "setup-info") {
        QString json = direct ? QString() : callDaemon("setupInfoJson");
        if (json.isEmpty()) {
            Monitor m;
            QString err;
            if (!m.initialize(&err)) {
                out() << "ERROR: " << err << "\n";
                return 1;
            }
            json = QString::fromUtf8(QJsonDocument(m.setupInfo()).toJson(QJsonDocument::Compact));
        }
        out() << json << "\n";
        return 0;
    }
    if (cmd == "diagnose") {
        QString json = direct ? QString() : callDaemon("diagnosticsJson");
        if (json.isEmpty()) {
            Monitor m;
            QString err;
            m.initialize(&err);
            json = QString::fromUtf8(QJsonDocument(m.diagnostics()).toJson(QJsonDocument::Indented));
        }
        out() << json << "\n";
        return 0;
    }
    if (cmd == "history") {
        const int days = args.value(0, "30").toInt();
        QString json = direct ? QString() : callDaemon("historyJson", {days});
        if (json.isEmpty()) {
            Monitor m;
            QString err;
            m.initialize(&err);
            json = QString::fromUtf8(QJsonDocument(m.historyStats(days)).toJson(QJsonDocument::Indented));
        }
        out() << json << "\n";
        return 0;
    }
    if (cmd == "export") {
        const int days = args.value(0, "30").toInt();
        const QString path = args.value(1, SettingsStore::dataDir() + "/history-export.json");
        QString res = direct ? QString() : callDaemon("exportHistory", {days, path}, 8000);
        if (res.isEmpty()) {
            Monitor m;
            QString err;
            m.initialize(&err);
            QString e;
            if (!m.exportHistory(path, days, &e)) {
                out() << "ERROR: " << e << "\n";
                return 1;
            }
            res = "OK: " + path;
        }
        out() << res << "\n";
        return res.startsWith("OK") ? 0 : 1;
    }
    if (cmd == "settings") {
        const QString sub = args.value(0, "get");
        if (sub == "get") {
            QString json = direct ? QString() : callDaemon("settingsJson");
            if (json.isEmpty()) {
                Monitor m;
                QString err;
                m.initialize(&err);
                json = QString::fromUtf8(QJsonDocument(m.settings().toJson()).toJson(QJsonDocument::Indented));
            }
            out() << json << "\n";
            return 0;
        }
        out() << "settings get\n";
        return 0;
    }
    out() << "Unknown command: " << cmd << "\n";
    return 2;
}
