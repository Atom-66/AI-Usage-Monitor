#include "appcontroller.h"
#include "core/settings.h"

#include <QAction>
#include <QApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStyleHints>
#include <QTimer>

namespace aium {

static const char *kService = "io.github.atom66.AIUsageMonitor";
static const char *kPath = "/io/github/atom66/AIUsageMonitor";
static const char *kIface = "io.github.atom66.AIUsageMonitor";

AppController::AppController(QObject *parent) : QObject(parent)
{
    connectToBackend();
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        m_tray = new QSystemTrayIcon(QIcon(":/assets/icons/ai-usage-monitor.svg"), this);
        m_menu = new QMenu();
        QAction *openAct = m_menu->addAction(QStringLiteral("Open AI Usage Monitor"));
        connect(openAct, &QAction::triggered, this, &AppController::showWindowRequested);
        QAction *refreshAct = m_menu->addAction(QStringLiteral("Refresh all"));
        connect(refreshAct, &QAction::triggered, this, &AppController::refreshAll);
        m_menu->addSeparator();
        QAction *quitAct = m_menu->addAction(QStringLiteral("Quit"));
        connect(quitAct, &QAction::triggered, qApp, &QApplication::quit);
        m_tray->setContextMenu(m_menu);
        connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
                emit showWindowRequested();
        });
        m_tray->show();
    }
    if (auto *hints = QGuiApplication::styleHints()) {
        connect(hints, &QStyleHints::colorSchemeChanged, this, [this]() { emit themeChanged(); });
    }
}

AppController::~AppController()
{
    delete m_menu;
}

void AppController::connectToBackend()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected() && bus.interface()->isServiceRegistered(kService)) {
        QDBusInterface iface(kService, kPath, kIface, bus);
        if (iface.isValid()) {
            QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kIface, "snapshotJson");
            const QDBusMessage reply = bus.call(msg, QDBus::Block, 2500);
            if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
                m_daemonConnected = true;
                m_snapshotJson = reply.arguments().constFirst().toString();
                bus.connect(kService, kPath, kIface, "snapshotChanged", this, SLOT(onDaemonSnapshotSignal()));
                loadStrings(currentSettingsLanguage());
                updateTray();
                return;
            }
        }
    }
    m_daemonConnected = false;
    m_useLocal = true;
    m_local = std::make_unique<Monitor>();
    QString error;
    if (m_local->initialize(&error)) {
        connect(m_local.get(), &Monitor::snapshotChanged, this, &AppController::onSnapshotChanged);
        m_local->start();
        onSnapshotChanged();
    } else {
        qWarning("aium-app: local monitor failed to initialize: %s", qPrintable(error));
    }
}

QString AppController::currentSettingsLanguage() const
{
    const QJsonObject snap = QJsonDocument::fromJson(m_snapshotJson.toUtf8()).object();
    return snap.value("settings").toObject().value("language").toString("en");
}

void AppController::loadStrings(const QString &language)
{
    m_language = language == "pl" ? "pl" : "en";
    QFile f(QStringLiteral(":/i18n/%1.json").arg(m_language));
    if (f.open(QIODevice::ReadOnly)) {
        m_stringsJson = QString::fromUtf8(f.readAll());
        m_stringsLoaded = true;
    }
    emit stringsChanged();
}

QString AppController::providerTypesJson() const
{
    const QJsonObject snap = QJsonDocument::fromJson(m_snapshotJson.toUtf8()).object();
    const QJsonObject types = snap.value("providerTypes").toObject();
    if (!types.isEmpty())
        return QString::fromUtf8(QJsonDocument(types).toJson(QJsonDocument::Compact));
    return QStringLiteral("{}");
}

bool AppController::darkMode() const
{
    const QJsonObject snap = QJsonDocument::fromJson(m_snapshotJson.toUtf8()).object();
    const QString theme = snap.value("settings").toObject().value("theme").toString("system");
    if (theme == "dark")
        return true;
    if (theme == "light")
        return false;
    if (auto *hints = QGuiApplication::styleHints())
        return hints->colorScheme() == Qt::ColorScheme::Dark;
    return false;
}

QString AppController::startupView() const
{
    return QString::fromLocal8Bit(qgetenv("AIUM_STARTUP_VIEW"));
}

QString AppController::startupProvider() const
{
    return QString::fromLocal8Bit(qgetenv("AIUM_STARTUP_PROVIDER"));
}

bool AppController::startMinimized() const
{
    return QCoreApplication::arguments().contains(QStringLiteral("--minimized"));
}

QString AppController::daemonCall(const QString &method, const QVariantList &args, int timeoutMs)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return {};
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kIface, method);
    msg.setArguments(args);
    const QDBusMessage reply = bus.call(msg, QDBus::Block, timeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return {};
    return reply.arguments().constFirst().toString();
}

bool AppController::daemonCallBool(const QString &method)
{
    return !daemonCall(method, {}, 1000).isEmpty();
}

void AppController::reload()
{
    if (m_useLocal && m_local) {
        onSnapshotChanged();
        return;
    }
    const QString json = daemonCall("snapshotJson");
    if (!json.isEmpty()) {
        m_snapshotJson = json;
        const QString lang = currentSettingsLanguage();
        if (!m_stringsLoaded || lang != m_language)
            loadStrings(lang);
        updateTray();
        emit snapshotChanged();
    }
}

void AppController::onSnapshotChanged()
{
    if (!m_local)
        return;
    m_snapshotJson = m_local->snapshotJsonString();
    const QString lang = currentSettingsLanguage();
    if (!m_stringsLoaded || lang != m_language)
        loadStrings(lang);
    updateTray();
    emit snapshotChanged();
}

void AppController::onDaemonSnapshotSignal()
{
    reload();
}

void AppController::refreshAll()
{
    if (m_useLocal && m_local) {
        m_local->refreshAll(true);
        return;
    }
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kIface, "refreshAll");
    QDBusConnection::sessionBus().call(msg, QDBus::NoBlock);
    QTimer::singleShot(2500, this, &AppController::reload);
}

QString AppController::refreshProvider(const QString &id)
{
    if (m_useLocal && m_local)
        return m_local->refreshProvider(id, true);
    const QString res = daemonCall("refreshProvider", {id}, 1500);
    QTimer::singleShot(2500, this, &AppController::reload);
    return res;
}

QString AppController::saveSettings(const QString &settingsJson)
{
    const QJsonDocument doc = QJsonDocument::fromJson(settingsJson.toUtf8());
    if (!doc.isObject())
        return QStringLiteral("ERROR: invalid JSON");
    const bool autostart = doc.object().value("autostart").toBool(false);
    syncAutostart(autostart);
    QString result;
    if (m_useLocal && m_local) {
        QString error;
        result = m_local->updateSettings(doc.object(), &error) ? QStringLiteral("OK")
                                                                : QStringLiteral("ERROR: ") + error;
    } else {
        result = daemonCall("setSettingsJson", {settingsJson}, 4000);
    }
    if (result == "OK") {
        loadStrings(doc.object().value("language").toString("en"));
        reload();
        emit themeChanged();
    }
    return result;
}

QString AppController::addProvider(const QString &type)
{
    QString result;
    if (m_useLocal && m_local) {
        QString error;
        result = m_local->addProvider(type, &error);
        if (result.isEmpty())
            return QStringLiteral("ERROR: ") + error;
    } else {
        result = daemonCall("addProvider", {type}, 3000);
    }
    reload();
    return result;
}

QString AppController::removeProvider(const QString &id)
{
    const QString result = m_useLocal && m_local
                               ? (m_local->removeProvider(id) ? QStringLiteral("OK") : QStringLiteral("ERROR"))
                               : daemonCall("removeProvider", {id}, 3000);
    reload();
    return result;
}

QString AppController::setSecret(const QString &providerId, const QString &secret)
{
    if (m_useLocal && m_local) {
        QString error;
        const QString res = m_local->setProviderSecret(providerId, secret, &error);
        return res == "stored" ? "OK" : QStringLiteral("ERROR: ") + error;
    }
    return daemonCall("setSecret", {providerId, secret}, 3000);
}

QString AppController::clearSecret(const QString &providerId)
{
    if (m_useLocal && m_local)
        return m_local->removeProviderSecret(providerId) ? "OK" : "ERROR";
    return daemonCall("clearSecret", {providerId}, 3000);
}

QString AppController::history(int days)
{
    if (m_useLocal && m_local)
        return QString::fromUtf8(QJsonDocument(m_local->historyStats(days)).toJson(QJsonDocument::Indented));
    const QString json = daemonCall("historyJson", {days}, 3000);
    if (!json.isEmpty())
        return json;
    HistoryStore store;
    if (store.open())
        return QString::fromUtf8(QJsonDocument(store.historyStats(days)).toJson(QJsonDocument::Indented));
    return "{}";
}

QString AppController::diagnostics()
{
    if (m_useLocal && m_local)
        return QString::fromUtf8(QJsonDocument(m_local->diagnostics()).toJson(QJsonDocument::Indented));
    const QString json = daemonCall("diagnosticsJson", {}, 3000);
    if (!json.isEmpty())
        return json;
    Monitor m;
    QString err;
    m.initialize(&err);
    return QString::fromUtf8(QJsonDocument(m.diagnostics()).toJson(QJsonDocument::Indented));
}

QString AppController::exportHistory(int days, const QString &path)
{
    if (m_useLocal && m_local) {
        QString error;
        return m_local->exportHistory(path, days, &error) ? "OK: " + path : "ERROR: " + error;
    }
    return daemonCall("exportHistory", {days, path}, 8000);
}

QString AppController::exportHistoryDefault(int days)
{
    const QString path = QDir::homePath() + QStringLiteral("/ai-usage-monitor-history-%1d.json").arg(days);
    return exportHistory(days, path);
}

void AppController::triggerTrayActivation()
{
    emit showWindowRequested();
}

void AppController::syncAutostart(bool enabled)
{
    const QString dir = QDir::homePath() + "/.config/autostart";
    const QString path = dir + "/ai-usage-monitor.desktop";
    if (enabled) {
        QDir().mkpath(dir);
        QFile f(path);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            f.write("[Desktop Entry]\nType=Application\nName=AI Usage Monitor\n"
                    "Comment=Monitor AI subscriptions and quotas\n"
                    "Exec=aium-app --minimized\nIcon=ai-usage-monitor\n"
                    "X-KDE-StartupNotify=false\nX-GNOME-Autostart-enabled=true\n");
        }
    } else {
        QFile::remove(path);
    }
}

void AppController::updateTray()
{
    if (!m_tray)
        return;
    const QJsonObject snap = QJsonDocument::fromJson(m_snapshotJson.toUtf8()).object();
    const QJsonObject settings = snap.value("settings").toObject();
    const QString panelProvider = settings.value("panelProviderId").toString();
    const QString panelLimit = settings.value("panelLimitId").toString();
    QStringList lines;
    for (const auto &pv : snap.value("providers").toArray()) {
        const QJsonObject p = pv.toObject();
        const QString pid = p.value("id").toString();
        const QString pname = p.value("name").toString();
        for (const auto &lv : p.value("limits").toArray()) {
            const QJsonObject l = lv.toObject();
            if (l.value("hidden").toBool() || !l.value("hasPercent").toBool())
                continue;
            if (!panelProvider.isEmpty() && pid != panelProvider)
                continue;
            if (!panelLimit.isEmpty() && l.value("id").toString() != panelLimit)
                continue;
            lines.append(QStringLiteral("%1 — %2: %3%")
                             .arg(pname, l.value("name").toString())
                             .arg(l.value("percent").toDouble(), 0, 'f', 0));
            if (panelProvider.isEmpty()) {
                if (lines.size() >= 4)
                    break;
                continue;
            }
            break;
        }
        if (!panelProvider.isEmpty() && lines.size() >= 1)
            break;
        if (panelProvider.isEmpty() && lines.size() >= 4)
            break;
    }
    if (lines.isEmpty())
        lines.append("AI Usage Monitor");
    m_tray->setToolTip(lines.join('\n'));
}

} // namespace aium
