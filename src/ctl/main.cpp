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
#include <QRegularExpression>
#include <QTextStream>
#include <QTimer>

using namespace aium;

namespace {
QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

int fail(const QString &message, int code = 1)
{
    out() << "ERROR: " << message << "\n";
    return code;
}

// Every JSON-producing command goes through the same serializer so the output format
// never depends on whether the payload came from the daemon, the cache file or a direct
// fetch: `--json` is compact single-line JSON, the default is indented JSON.
void emitJson(const QString &raw, bool compact)
{
    const QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
    if (doc.isObject() || doc.isArray()) {
        out() << QString::fromUtf8(doc.toJson(compact ? QJsonDocument::Compact : QJsonDocument::Indented)) << "\n";
        return;
    }
    out() << raw.trimmed() << "\n";
}

bool parseDays(const QString &text, int *days)
{
    bool ok = false;
    const int value = text.toInt(&ok);
    if (!ok || value < 1 || value > 3650 || QString::number(value) != text)
        return false;
    *days = value;
    return true;
}

int directTimeoutMs()
{
    bool ok = false;
    const int ms = qEnvironmentVariableIntValue("AIUM_DIRECT_TIMEOUT_MS", &ok);
    if (ok && ms > 0)
        return ms;
    return 25000;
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

// Runs a direct in-process fetch. An empty providerId refreshes every enabled provider,
// otherwise only that provider is fetched. A timeout is a hard failure: callers must not
// print or trust a partial snapshot.
int runDirect(Monitor &monitor, const QString &providerId = QString())
{
    if (!providerId.isEmpty()) {
        // Validate the provider against the configuration with a read-only probe first so
        // an unknown id never creates a config/history/cache as a side effect of failing.
        Monitor probe;
        probe.setReadOnly(true);
        QString probeError;
        if (!probe.initialize(&probeError))
            return fail(probeError, 1);
        if (!probe.hasEnabledProvider(providerId))
            return fail(QStringLiteral("provider not enabled or not found: ") + providerId, 1);
    }
    QString error;
    if (!monitor.initialize(&error))
        return fail(error, 1);
    monitor.setAutoStartProviders(true);
    if (providerId.isEmpty()) {
        monitor.refreshAll(false);
    } else {
        const QString started = monitor.refreshProvider(providerId, false);
        if (started != QLatin1String("refresh started"))
            return fail(started.isEmpty() ? QStringLiteral("provider not found: ") + providerId : started, 1);
    }
    if (!monitor.isBusy())
        return 0;

    const int timeoutMs = directTimeoutMs();
    QEventLoop loop;
    QTimer poll;
    QTimer timeout;
    poll.setInterval(200);
    timeout.setSingleShot(true);
    bool timedOut = false;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&]() {
        if (!monitor.isBusy())
            loop.quit();
    });
    QObject::connect(&timeout, &QTimer::timeout, &loop, [&]() {
        timedOut = true;
        loop.quit();
    });
    poll.start();
    timeout.start(timeoutMs);
    loop.exec();
    if (timedOut && monitor.isBusy())
        return fail(QStringLiteral("direct refresh timed out after %1 ms").arg(timeoutMs), 1);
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

    bool direct = false;
    bool compactJson = false;
    bool noDirect = false;
    QStringList positioned;
    for (const QString &arg : args) {
        const bool known = arg == "--direct" || arg == "--json" || arg == "--no-direct" || arg == "--cached";
        bool allowed = false;
        if (cmd == "snapshot" || cmd == "refresh")
            allowed = known;
        else if (cmd == "history" || cmd == "export" || cmd == "settings")
            allowed = arg == "--direct" || arg == "--json";
        else if (cmd == "providers")
            allowed = arg == "--json";
        else if (cmd == "diagnose" || cmd == "setup-info")
            allowed = arg == "--direct" || arg == "--json";

        if (arg.startsWith("-")) {
            if (!known)
                return fail(QStringLiteral("unknown option: %1").arg(arg), 2);
            if (!allowed)
                return fail(QStringLiteral("option %1 is not valid for %2").arg(arg, cmd), 2);
            if (arg == "--direct")
                direct = true;
            else if (arg == "--json")
                compactJson = true;
            else
                noDirect = true;
            continue;
        }
        positioned.append(arg);
    }
    if (direct && noDirect)
        return fail(QStringLiteral("--direct and --no-direct are mutually exclusive"), 2);

    if (cmd == "version") {
        if (!positioned.isEmpty())
            return fail(QStringLiteral("unexpected argument: %1").arg(positioned.first()), 2);
        out() << AIUM_VERSION << "\n";
        return 0;
    }
    if (cmd == "applet-json") {
        if (!positioned.isEmpty())
            return fail(QStringLiteral("unexpected argument: %1").arg(positioned.first()), 2);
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
        if (!positioned.isEmpty())
            return fail(QStringLiteral("unexpected argument: %1").arg(positioned.first()), 2);
        QString json;
        if (direct) {
            Monitor m;
            m.setReadOnly(true);
            if (runDirect(m) != 0)
                return 1;
            json = m.snapshotJsonString();
        } else {
            json = callDaemon("snapshotJson", {}, 1200);
            if (json.isEmpty())
                json = readCache();
            if (json.isEmpty() && !noDirect) {
                Monitor m;
                m.setReadOnly(true);
                if (runDirect(m) == 0)
                    json = m.snapshotJsonString();
            }
        }
        if (json.isEmpty())
            return fail(QStringLiteral("no snapshot available"), 1);
        emitJson(json, compactJson);
        return 0;
    }
    if (cmd == "refresh") {
        if (positioned.size() > 1)
            return fail(QStringLiteral("unexpected argument: %1").arg(positioned.value(1)), 2);
        const QString providerId = positioned.value(0);
        if (!providerId.isEmpty()
            && !QRegularExpression(QStringLiteral("^[A-Za-z0-9._-]+$")).match(providerId).hasMatch())
            return fail(QStringLiteral("invalid provider id: %1").arg(providerId), 2);
        if (direct) {
            Monitor m;
            if (runDirect(m, providerId) != 0)
                return 1;
            emitJson(m.snapshotJsonString(), compactJson);
            return 0;
        }
        const QString res = providerId.isEmpty() ? callDaemon("refreshAll", {}, 1500)
                                                 : callDaemon("refreshProvider", {providerId}, 1000);
        if (res.isEmpty() && noDirect)
            return fail(QStringLiteral("daemon unavailable"), 1);
        if (!res.isEmpty()) {
            if (res == QLatin1String("started") || res == QLatin1String("refresh started")) {
                out() << res << "\n";
                return 0;
            }
            return fail(res.startsWith(QLatin1String("ERROR:")) ? res.mid(6).trimmed() : res, 1);
        }
        Monitor m;
        if (runDirect(m, providerId) != 0)
            return 1;
        emitJson(m.snapshotJsonString(), compactJson);
        return 0;
    }
    if (cmd == "providers") {
        if (!positioned.isEmpty())
            return fail(QStringLiteral("unexpected argument: %1").arg(positioned.first()), 2);
        Monitor m;
        m.setReadOnly(true);
        QString err;
        if (!m.initialize(&err))
            return fail(err, 1);
        emitJson(QString::fromUtf8(QJsonDocument(m.providerTypesArray()).toJson(QJsonDocument::Indented)), compactJson);
        return 0;
    }
    if (cmd == "setup-info") {
        if (!positioned.isEmpty())
            return fail(QStringLiteral("unexpected argument: %1").arg(positioned.first()), 2);
        QString json = direct ? QString() : callDaemon("setupInfoJson");
        if (json.isEmpty()) {
            Monitor m;
            m.setReadOnly(true);
            QString err;
            if (!m.initialize(&err))
                return fail(err, 1);
            json = QString::fromUtf8(QJsonDocument(m.setupInfo()).toJson(QJsonDocument::Compact));
        }
        emitJson(json, compactJson);
        return 0;
    }
    if (cmd == "diagnose") {
        if (!positioned.isEmpty())
            return fail(QStringLiteral("unexpected argument: %1").arg(positioned.first()), 2);
        QString json = direct ? QString() : callDaemon("diagnosticsJson");
        if (json.isEmpty()) {
            Monitor m;
            m.setReadOnly(true);
            QString err;
            if (!m.initialize(&err))
                return fail(err, 1);
            json = QString::fromUtf8(QJsonDocument(m.diagnostics()).toJson(QJsonDocument::Indented));
        }
        emitJson(json, compactJson);
        return 0;
    }
    if (cmd == "history") {
        if (positioned.size() > 1)
            return fail(QStringLiteral("unexpected argument: %1").arg(positioned.value(1)), 2);
        int days = 30;
        if (!positioned.isEmpty() && !parseDays(positioned.value(0), &days))
            return fail(QStringLiteral("invalid days: %1 (expected integer 1-3650)").arg(positioned.value(0)), 2);
        QString json = direct ? QString() : callDaemon("historyJson", {days});
        if (json.isEmpty()) {
            Monitor m;
            m.setReadOnly(true);
            QString err;
            if (!m.initialize(&err))
                return fail(err, 1);
            json = QString::fromUtf8(QJsonDocument(m.historyStats(days)).toJson(QJsonDocument::Indented));
        }
        emitJson(json, compactJson);
        return 0;
    }
    if (cmd == "export") {
        if (positioned.size() > 2)
            return fail(QStringLiteral("unexpected argument: %1").arg(positioned.value(2)), 2);
        int days = 30;
        if (!positioned.isEmpty() && !parseDays(positioned.value(0), &days))
            return fail(QStringLiteral("invalid days: %1 (expected integer 1-3650)").arg(positioned.value(0)), 2);
        const QString path = positioned.size() > 1 ? positioned.value(1)
                                                   : SettingsStore::dataDir() + "/history-export.json";
        QString res = direct ? QString() : callDaemon("exportHistory", {days, path}, 8000);
        if (res.isEmpty()) {
            Monitor m;
            m.setReadOnly(true);
            QString err;
            if (!m.initialize(&err))
                return fail(err, 1);
            QString e;
            if (!m.exportHistory(path, days, &e))
                return fail(e, 1);
            res = "OK: " + path;
        }
        out() << res << "\n";
        return res.startsWith(QLatin1String("OK")) ? 0 : 1;
    }
    if (cmd == "settings") {
        if (positioned.size() > 1)
            return fail(QStringLiteral("unexpected argument: %1").arg(positioned.value(1)), 2);
        const QString sub = positioned.isEmpty() ? QStringLiteral("get") : positioned.value(0);
        if (sub != QLatin1String("get"))
            return fail(QStringLiteral("unknown settings subcommand: %1 (supported: get)").arg(sub), 2);
        QString json = direct ? QString() : callDaemon("settingsJson");
        if (json.isEmpty()) {
            Monitor m;
            m.setReadOnly(true);
            QString err;
            if (!m.initialize(&err))
                return fail(err, 1);
            json = QString::fromUtf8(QJsonDocument(m.settings().toJson()).toJson(QJsonDocument::Indented));
        }
        emitJson(json, compactJson);
        return 0;
    }
    out() << "Unknown command: " << cmd << "\n";
    return 2;
}
