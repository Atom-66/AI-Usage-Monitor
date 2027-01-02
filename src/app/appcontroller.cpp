#include "appcontroller.h"
#include "core/settings.h"
#include "core/detection.h"
#include "core/codexauth.h"
#include "providers/providers.h"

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
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QDesktopServices>
#include <QCryptographicHash>
#include <QRandomGenerator>
#include <QUrl>
#include <QUrlQuery>
#include <QHostAddress>
#include <QFileInfo>
#include <QJsonParseError>
#include <QStandardPaths>

namespace aium {

static const char *kService = "io.github.atom66.AIUsageMonitor";
static const char *kPath = "/io/github/atom66/AIUsageMonitor";
static const char *kIface = "io.github.atom66.AIUsageMonitor";

AppController::AppController(QObject *parent) : QObject(parent)
{
    connectToBackend();
    refreshSetupInfo();
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        // Prefer the named symbolic icon so the StatusNotifierItem exposes IconName to
        // Plasma, which recolors symbolic icons for the current panel theme. The full-colour
        // app icon stays for the window/task manager and is only a fallback here.
        QIcon trayIcon = QIcon::fromTheme(QStringLiteral("ai-usage-monitor-symbolic"),
                                           QIcon(QStringLiteral(":/assets/icons/ai-usage-monitor.svg")));
        m_tray = new QSystemTrayIcon(trayIcon, this);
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
    cleanupHermesLogin();
    cleanupBrowserLogin();
    delete m_menu;
}

void AppController::connectToBackend()
{
    // Tests and isolated runs can force the in-process monitor. Unsetting
    // DBUS_SESSION_BUS_ADDRESS is not enough: libdbus autolaunch can still discover
    // the real session bus and attach to an installed daemon with its own config.
    const bool forceLocal = qEnvironmentVariableIntValue("AIUM_FORCE_LOCAL") == 1;
    if (!forceLocal) {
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

QString AppController::cliOptionValue(const QStringList &args, const QString &name)
{
    for (int i = 0; i < args.size(); ++i) {
        const QString &arg = args.at(i);
        if (arg == name && i + 1 < args.size())
            return args.at(i + 1);
        if (arg.startsWith(name + QLatin1Char('=')))
            return arg.mid(name.size() + 1);
    }
    return {};
}

QString AppController::startupView() const
{
    const QStringList args = QCoreApplication::arguments();
    if (args.contains(QStringLiteral("--wizard")))
        return QStringLiteral("wizard");
    if (args.contains(QStringLiteral("--settings"))
        || args.contains(QStringLiteral("--settings-section"))
        || args.contains(QStringLiteral("--settings-provider"))
        || args.contains(QStringLiteral("--settings-advanced")))
        return QStringLiteral("settings");
    const QString env = QString::fromLocal8Bit(qgetenv("AIUM_STARTUP_VIEW"));
    if (!env.isEmpty())
        return env;
    return {};
}

bool AppController::startupWizard() const
{
    return startupView() == "wizard";
}

int AppController::startupSettingsSection() const
{
    const QStringList args = QCoreApplication::arguments();
    bool ok = false;
    int section = cliOptionValue(args, QStringLiteral("--settings-section")).toInt(&ok);
    if (!ok)
        section = qEnvironmentVariableIntValue("AIUM_SETTINGS_SECTION");
    return (section >= 0 && section <= 3) ? section : 0;
}

bool AppController::startupSettingsAdvanced() const
{
    const QStringList args = QCoreApplication::arguments();
    if (args.contains(QStringLiteral("--settings-advanced"))
        || cliOptionValue(args, QStringLiteral("--settings-advanced")).compare(QLatin1String("1")) == 0)
        return true;
    return qEnvironmentVariableIntValue("AIUM_SETTINGS_ADVANCED") == 1;
}

QString AppController::startupSettingsProvider() const
{
    const QStringList args = QCoreApplication::arguments();
    const QString provider = cliOptionValue(args, QStringLiteral("--settings-provider"));
    if (!provider.isEmpty())
        return provider;
    return QString::fromLocal8Bit(qgetenv("AIUM_SETTINGS_PROVIDER"));
}

void AppController::activateFromCommandLine(const QStringList &args)
{
    const bool wizard = args.contains(QStringLiteral("--wizard"));
    const bool hasSettingsOption = args.contains(QStringLiteral("--settings"))
                                   || args.contains(QStringLiteral("--settings-section"))
                                   || args.contains(QStringLiteral("--settings-provider"))
                                   || args.contains(QStringLiteral("--settings-advanced"));
    bool ok = false;
    int section = cliOptionValue(args, QStringLiteral("--settings-section")).toInt(&ok);
    if (!ok || section < 0 || section > 3)
        section = 0;
    const bool advanced = args.contains(QStringLiteral("--settings-advanced"))
                           || cliOptionValue(args, QStringLiteral("--settings-advanced")).compare(QLatin1String("1")) == 0;
    const QString provider = cliOptionValue(args, QStringLiteral("--settings-provider"));
    if (wizard) {
        qInfo("aium-app: activation wizard");
        emit wizardRequested();
        return;
    }
    if (hasSettingsOption) {
        qInfo("aium-app: activation settings section=%d provider=%s", section, provider.toUtf8().constData());
        emit settingsRequested(section, advanced, provider);
        return;
    }
    emit showWindowRequested();
}

void AppController::refreshSetupInfo()
{
    QString info;
    if (m_useLocal && m_local) {
        info = QString::fromUtf8(QJsonDocument(m_local->setupInfo()).toJson(QJsonDocument::Compact));
    } else {
        info = daemonCall(QStringLiteral("setupInfoJson"), {}, 3000);
    }
    if (!info.isEmpty()) {
        m_setupInfoJson = info;
        emit setupInfoChanged();
    }
}

QString AppController::useExistingAuth(const QString &providerId)
{
    QString res;
    if (m_useLocal && m_local) {
        QString err;
        const QString detail = m_local->useExistingAuth(providerId, &err);
        res = detail.isEmpty() ? QStringLiteral("ERROR: ") + err : QStringLiteral("OK: ") + detail;
    } else {
        res = daemonCall(QStringLiteral("useExistingAuth"), {providerId}, 3000);
    }
    if (res.startsWith(QStringLiteral("OK"))) {
        refreshSetupInfo();
        QTimer::singleShot(1500, this, &AppController::reload);
    }
    return res;
}

QString AppController::disconnectProvider(const QString &providerId)
{
    QString res;
    if (m_useLocal && m_local) {
        QString err;
        if (!m_local->disconnectProvider(providerId, &err))
            return err.isEmpty() ? QStringLiteral("ERROR: could not disconnect provider") : err;
        res = QStringLiteral("OK");
    } else {
        res = daemonCall(QStringLiteral("disconnectProvider"), {providerId}, 4000);
    }
    if (res == QLatin1String("OK") || res.startsWith(QLatin1String("OK"))) {
        refreshSetupInfo();
        reload();
        QTimer::singleShot(1200, this, &AppController::reload);
        return QStringLiteral("OK");
    }
    return res.isEmpty() ? QStringLiteral("ERROR: could not disconnect provider") : res;
}

QString AppController::installComponent(const QString &component)
{
    if (component != QLatin1String("antigravity-cli"))
        return QStringLiteral("ERROR: unknown component");
    if (m_installProcess && m_installProcess->state() != QProcess::NotRunning)
        return QStringLiteral("already running");
    if (!m_installProcess) {
        m_installProcess = new QProcess(this);
        m_installProcess->setProcessChannelMode(QProcess::MergedChannels);
        connect(m_installProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                [this](int code, QProcess::ExitStatus) {
                    const QString out = QString::fromUtf8(m_installProcess->readAll()).trimmed();
                    const QString lastLines = out.right(1200);
                    emit componentInstallFinished(code == 0, lastLines);
                    refreshSetupInfo();
                });
        connect(m_installProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
            const QString msg = m_installProcess->errorString();
            emit componentInstallFinished(false, msg);
        });
    }
    // Official Antigravity CLI user-space installer (no sudo, installs to ~/.local/bin).
    m_installProcess->start(QStringLiteral("/bin/bash"),
                            {QStringLiteral("-c"),
                             QStringLiteral("curl -fsSL https://antigravity.google/cli/install.sh | bash")});
    if (!m_installProcess->waitForStarted(3000))
        return QStringLiteral("ERROR: could not start installer");
    return QStringLiteral("started");
}

namespace {
QString b64url(const QByteArray &data)
{
    return QString::fromLatin1(data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

bool hermesUrlAllowed(const QString &baseUrl)
{
    const QUrl u(baseUrl);
    if (!u.isValid() || u.host().isEmpty())
        return false;
    if (u.scheme() == "https")
        return true;
    if (u.scheme() != "http")
        return false;
    const QString h = u.host().toLower();
    if (h == "localhost" || h == "::1" || h.startsWith("127."))
        return true;
    if (h.startsWith("192.168.") || h.startsWith("10."))
        return true;
    if (h.startsWith("172.")) {
        bool ok = false;
        const int second = h.section('.', 1, 1).toInt(&ok);
        return ok && second >= 16 && second <= 31;
    }
    return false;
}

} // namespace

bool AppController::setProviderBaseUrl(const QString &providerId, const QString &baseUrl)
{
    const QString trimmed = baseUrl.trimmed();
    if (m_useLocal && m_local) {
        QJsonObject settings = m_local->settings().toJson();
        QJsonArray providers = settings.value("providers").toArray();
        bool found = false;
        for (int i = 0; i < providers.size(); ++i) {
            QJsonObject p = providers.at(i).toObject();
            if (p.value("id").toString() == providerId) {
                QJsonObject opts = p.value("options").toObject();
                opts.insert("baseUrl", trimmed);
                p.insert("options", opts);
                providers[i] = p;
                found = true;
            }
        }
        if (!found)
            return false;
        settings.insert("providers", providers);
        QString err;
        return m_local->updateSettings(settings, &err);
    }
    const QString json = daemonCall(QStringLiteral("settingsJson"));
    const QJsonObject settings = QJsonDocument::fromJson(json.toUtf8()).object();
    QJsonArray providers = settings.value("providers").toArray();
    bool found = false;
    for (int i = 0; i < providers.size(); ++i) {
        QJsonObject p = providers.at(i).toObject();
        if (p.value("id").toString() == providerId) {
            QJsonObject opts = p.value("options").toObject();
            opts.insert("baseUrl", trimmed);
            p.insert("options", opts);
            providers[i] = p;
            found = true;
        }
    }
    if (!found)
        return false;
    QJsonObject updated = settings;
    updated.insert("providers", providers);
    const QString res = daemonCall(QStringLiteral("setSettingsJson"),
                                   {QString::fromUtf8(QJsonDocument(updated).toJson(QJsonDocument::Compact))}, 4000);
    return res == "OK" || res.startsWith("OK");
}

void AppController::cleanupHermesLogin()
{
    if (m_oauthTimer) {
        m_oauthTimer->stop();
        m_oauthTimer->deleteLater();
        m_oauthTimer = nullptr;
    }
    if (m_oauthServer) {
        m_oauthServer->close();
        m_oauthServer->deleteLater();
        m_oauthServer = nullptr;
    }
    m_oauthVerifier.clear();
    m_oauthState.clear();
}

void AppController::failHermesLogin(const QString &message)
{
    cleanupHermesLogin();
    emit hermesLoginFinished(false, message);
}

void AppController::exchangeHermesCode(const QString &code)
{
    const QJsonObject body{{"code", code}, {"code_verifier", m_oauthVerifier}};
    const QString base = m_oauthBaseUrl;
    const QString providerId = m_oauthProviderId;
    m_oauthHttp.postJson(QUrl(base + QStringLiteral("/auth/native/token")),
                         {{"Accept", "application/json"}, {"Content-Type", "application/json"}},
                         QJsonDocument(body), 15000,
                         [this, base, providerId](const HttpResponse &resp) {
                             if (!resp.ok() || !resp.json.isObject()
                                 || resp.json.object().value("access_token").toString().isEmpty()) {
                                 failHermesLogin(QStringLiteral("Hermes sign-in token exchange failed (HTTP %1)").arg(resp.status));
                                 return;
                             }
                             const QJsonObject tokenSet = resp.json.object();
                             const QString tokenJson = QString::fromUtf8(QJsonDocument(tokenSet).toJson(QJsonDocument::Compact));
                             QString res;
                             if (m_useLocal && m_local) {
                                 QString err;
                                 res = m_local->setProviderSecret(providerId, tokenJson, &err);
                                 if (res == "stored")
                                     m_local->refreshProvider(providerId, false);
                             } else {
                                 res = daemonCall(QStringLiteral("setSecret"), {providerId, tokenJson}, 4000);
                                 if (res.startsWith("stored")) {
                                     QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kIface, "refreshProvider");
                                     msg.setArguments({providerId});
                                     QDBusConnection::sessionBus().call(msg, QDBus::NoBlock);
                                     QTimer::singleShot(2500, this, &AppController::reload);
                                 }
                             }
                             cleanupHermesLogin();
                             if (res == "stored" || res.startsWith("stored") || res == "OK" || res.startsWith("OK")) {
                                 emit hermesLoginFinished(true, QStringLiteral("Signed in to Hermes"));
                                 reload();
                             } else {
                                 emit hermesLoginFinished(false, QStringLiteral("Could not save Hermes session: ") + res);
                             }
                         });
}

void AppController::handleHermesCallback(const QByteArray &requestData)
{
    const int lineEnd = requestData.indexOf('\r');
    const QByteArray line = (lineEnd >= 0) ? requestData.left(lineEnd) : requestData;
    const QList<QByteArray> parts = line.split(' ');
    if (parts.size() < 2)
        return;
    const QString path = QString::fromUtf8(parts.at(1));
    const QUrl callbackUrl(QStringLiteral("http://127.0.0.1") + path);
    const QUrlQuery query(callbackUrl);
    const QString state = query.queryItemValue("state");
    const QString error = query.queryItemValue("error");
    const QString code = query.queryItemValue("code");
    if (state != m_oauthState) {
        return; // ignore forged callbacks with a wrong state
    }
    if (!error.isEmpty()) {
        failHermesLogin(QStringLiteral("Hermes sign-in was cancelled or rejected: ") + error);
        return;
    }
    if (code.isEmpty())
        return;
    // Stop accepting further callbacks before exchanging the one-time code.
    if (m_oauthServer) {
        m_oauthServer->close();
        m_oauthServer->deleteLater();
        m_oauthServer = nullptr;
    }
    if (m_oauthTimer) {
        m_oauthTimer->stop();
        m_oauthTimer->deleteLater();
        m_oauthTimer = nullptr;
    }
    exchangeHermesCode(code);
}

QString AppController::startHermesLogin(const QString &providerId, const QString &baseUrl)
{
    QString base = baseUrl.trimmed();
    while (base.endsWith('/'))
        base.chop(1);
    if (!hermesUrlAllowed(base))
        return QStringLiteral("ERROR: server URL must be https:// (or http:// on localhost/private LAN)");
    cleanupHermesLogin();
    cleanupBrowserLogin();
    if (!setProviderBaseUrl(providerId, base))
        return QStringLiteral("ERROR: cannot save Hermes server URL");
    m_oauthBaseUrl = base;
    m_oauthProviderId = providerId;
    QByteArray verifierBytes(32, 0);
    QByteArray stateBytes(24, 0);
    QRandomGenerator::system()->generate(verifierBytes.begin(), verifierBytes.end());
    QRandomGenerator::system()->generate(stateBytes.begin(), stateBytes.end());
    m_oauthVerifier = b64url(verifierBytes);
    m_oauthState = b64url(stateBytes);
    const QString challenge = b64url(QCryptographicHash::hash(m_oauthVerifier.toLatin1(), QCryptographicHash::Sha256));

    m_oauthServer = new QTcpServer(this);
    if (!m_oauthServer->listen(QHostAddress::LocalHost, 0)) {
        cleanupHermesLogin();
        return QStringLiteral("ERROR: cannot start local sign-in listener");
    }
    connect(m_oauthServer, &QTcpServer::newConnection, this, [this]() {
        while (m_oauthServer && m_oauthServer->hasPendingConnections()) {
            QTcpSocket *sock = m_oauthServer->nextPendingConnection();
            connect(sock, &QTcpSocket::readyRead, this, [this, sock]() {
                const QByteArray data = sock->readAll();
                const bool ok = data.contains("\r\n");
                if (ok) {
                    sock->write("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n\r\n"
                                "<html><body><h3>AI Usage Monitor</h3><p>Sign-in complete. You can close this tab and return to the app.</p></body></html>");
                    sock->disconnectFromHost();
                    handleHermesCallback(data);
                }
            });
            connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
        }
    });
    const quint16 port = m_oauthServer->serverPort();
    const QString redirectUri = QStringLiteral("http://127.0.0.1:%1/callback").arg(port);
    QUrl authorize(base + QStringLiteral("/auth/native/authorize"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("code_challenge"), challenge);
    q.addQueryItem(QStringLiteral("code_challenge_method"), QStringLiteral("S256"));
    q.addQueryItem(QStringLiteral("redirect_uri"), redirectUri);
    q.addQueryItem(QStringLiteral("state"), m_oauthState);
    authorize.setQuery(q);
    m_oauthTimer = new QTimer(this);
    m_oauthTimer->setSingleShot(true);
    connect(m_oauthTimer, &QTimer::timeout, this, [this]() {
        failHermesLogin(QStringLiteral("Hermes sign-in timed out"));
    });
    m_oauthTimer->start(180000);
    if (!QDesktopServices::openUrl(authorize)) {
        cleanupHermesLogin();
        return QStringLiteral("ERROR: could not open the system browser");
    }
    return QStringLiteral("started");
}

void AppController::cleanupBrowserLogin()
{
    ++m_browserGeneration;
    if (m_browserTimer) {
        m_browserTimer->stop();
        m_browserTimer->deleteLater();
        m_browserTimer = nullptr;
    }
    if (m_browserServer) {
        m_browserServer->close();
        m_browserServer->deleteLater();
        m_browserServer = nullptr;
    }
    m_browserPolling = false;
    m_browserProviderId.clear();
    m_browserMode.clear();
    m_browserConsoleUrl.clear();
    m_browserDeviceCode.clear();
    m_browserExpiresAt = {};
    m_browserVerifier.clear();
    m_browserState.clear();
    m_browserRedirectUri.clear();
    m_browserTokenUrl.clear();
}

void AppController::cancelBrowserLogin()
{
    cleanupBrowserLogin();
}

void AppController::failBrowserLogin(const QString &providerId, const QString &message)
{
    cleanupBrowserLogin();
    emit loginFinished(false, providerId, message);
}

void AppController::finishBrowserLogin(const QString &providerId, const QString &message)
{
    cleanupBrowserLogin();
    emit loginFinished(true, providerId, message);
}

QString AppController::providerConsoleUrl(const QString &providerId) const
{
    QString console;
    const QJsonObject snap = QJsonDocument::fromJson(m_snapshotJson.toUtf8()).object();
    for (const auto &pv : snap.value("settings").toObject().value("providers").toArray()) {
        const QJsonObject p = pv.toObject();
        if (p.value("id").toString() == providerId) {
            console = p.value("options").toObject().value("consoleUrl").toString().trimmed();
            break;
        }
    }
    if (console.isEmpty())
        console = QString::fromLocal8Bit(qgetenv("AIUM_OPENCODE_CONSOLE_URL")).trimmed();
    if (console.isEmpty())
        console = QStringLiteral("https://opencode.ai/console");
    while (console.endsWith('/'))
        console.chop(1);
    return console;
}

void AppController::pollOpenCodeDevice(int generation, const QString &providerId)
{
    if (generation != m_browserGeneration || m_browserMode != QLatin1String("opencode"))
        return;
    if (m_browserPolling)
        return;
    if (!m_browserExpiresAt.isValid() || QDateTime::currentDateTimeUtc() >= m_browserExpiresAt) {
        failBrowserLogin(providerId, QStringLiteral("OpenCode sign-in timed out"));
        return;
    }
    if (!m_browserHttp)
        m_browserHttp = std::make_unique<FormHttp>();
    m_browserPolling = true;
    const QString console = m_browserConsoleUrl;
    m_browserHttp->postForm(
        QUrl(console + QStringLiteral("/auth/device/token")),
        {{QStringLiteral("grant_type"), QStringLiteral("urn:ietf:params:oauth:grant-type:device_code")},
         {QStringLiteral("device_code"), m_browserDeviceCode},
         {QStringLiteral("client_id"), QStringLiteral("opencode-cli")}},
        15000, [this, generation, providerId](const HttpResponse &resp) {
            if (generation != m_browserGeneration)
                return;
            m_browserPolling = false;
            const QJsonObject o = resp.json.object();
            const QString access = o.value(QStringLiteral("access_token")).toString().trimmed();
            if (resp.status >= 200 && resp.status < 300 && !access.isEmpty()) {
                const QString refresh = o.value(QStringLiteral("refresh_token")).toString().trimmed();
                const bool expOk = o.value(QStringLiteral("expires_in")).isDouble();
                const qint64 secs = qint64(o.value(QStringLiteral("expires_in")).toDouble());
                QJsonObject tokenSet{
                    {QStringLiteral("type"), QStringLiteral("oauth")},
                    {QStringLiteral("access_token"), access},
                    {QStringLiteral("refresh_token"), refresh},
                };
                if (expOk && secs > 0)
                    tokenSet.insert(QStringLiteral("expires_at"),
                                    double(QDateTime::currentMSecsSinceEpoch() + secs * 1000));
                const QString org = o.value(QStringLiteral("org_id")).toString().trimmed();
                if (!org.isEmpty())
                    tokenSet.insert(QStringLiteral("org_id"), org);
                const QString tokenJson = QString::fromUtf8(
                    QJsonDocument(tokenSet).toJson(QJsonDocument::Compact));
                const QString res = setSecret(providerId, tokenJson);
                if (res == QLatin1String("OK") || res.startsWith(QLatin1String("OK"))
                    || res == QLatin1String("stored") || res.startsWith(QLatin1String("stored"))) {
                    if (m_useLocal && m_local) {
                        QTimer::singleShot(0, this, [this, providerId]() {
                            if (m_useLocal && m_local)
                                m_local->refreshProvider(providerId, false);
                        });
                    } else {
                        QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kIface, "refreshProvider");
                        msg.setArguments({providerId});
                        QDBusConnection::sessionBus().call(msg, QDBus::NoBlock);
                    }
                    refreshSetupInfo();
                    QTimer::singleShot(1500, this, &AppController::reload);
                    finishBrowserLogin(providerId, QStringLiteral("Signed in to OpenCode Go"));
                } else {
                    failBrowserLogin(providerId, QStringLiteral("Could not save OpenCode Go authorization"));
                }
                return;
            }
            const QString err = o.value(QStringLiteral("error")).toString();
            if (err == QLatin1String("authorization_pending"))
                return;
            if (err == QLatin1String("slow_down")) {
                if (m_browserTimer)
                    m_browserTimer->setInterval(m_browserTimer->interval() + 5000);
                return;
            }
            if (err == QLatin1String("access_denied")) {
                failBrowserLogin(providerId, QStringLiteral("OpenCode sign-in was cancelled or denied"));
                return;
            }
            if (err == QLatin1String("expired_token")) {
                failBrowserLogin(providerId, QStringLiteral("OpenCode sign-in expired; try again"));
                return;
            }
            if (err.isEmpty() && (resp.status == 0 || resp.status >= 500))
                return; // transient network/server failure: keep polling until timeout
            failBrowserLogin(providerId, err.isEmpty()
                                             ? QStringLiteral("OpenCode sign-in failed (HTTP %1)").arg(resp.status)
                                             : QStringLiteral("OpenCode sign-in failed: ") + err);
        });
}

QString AppController::startBrowserLogin(const QString &providerId, const QString &providerType)
{
    if (providerId.trimmed().isEmpty())
        return QStringLiteral("ERROR: missing provider id");
    cleanupHermesLogin();
    cleanupBrowserLogin();

    if (providerType == QLatin1String("opencode-go")) {
        const QString console = providerConsoleUrl(providerId);
        const QUrl consoleUrl(console);
        if (!consoleUrl.isValid() || consoleUrl.host().isEmpty()
            || (consoleUrl.scheme() != QLatin1String("https")
                && consoleUrl.scheme() != QLatin1String("http"))) {
            cleanupBrowserLogin();
            return QStringLiteral("ERROR: invalid OpenCode server URL");
        }
        if (!m_browserHttp)
            m_browserHttp = std::make_unique<FormHttp>();
        m_browserProviderId = providerId;
        m_browserMode = QStringLiteral("opencode");
        m_browserConsoleUrl = console;
        const int gen = ++m_browserGeneration;
        m_browserHttp->postForm(
            QUrl(console + QStringLiteral("/auth/device/code")),
            {{QStringLiteral("client_id"), QStringLiteral("opencode-cli")},
             {QStringLiteral("supports_org_scope"), QStringLiteral("true")}},
            15000, [this, gen, providerId, console](const HttpResponse &resp) {
                if (gen != m_browserGeneration)
                    return;
                const QJsonObject o = resp.json.object();
                const QString device = o.value(QStringLiteral("device_code")).toString();
                QString uri = o.value(QStringLiteral("verification_uri_complete")).toString();
                if (uri.isEmpty())
                    uri = o.value(QStringLiteral("verification_uri")).toString();
                if (!resp.ok() || device.isEmpty() || uri.isEmpty()) {
                    failBrowserLogin(providerId,
                                     QStringLiteral("Could not start OpenCode sign-in (HTTP %1)").arg(resp.status));
                    return;
                }
                // The live endpoint returns a root-relative verification path
                // (e.g. "/console/device?user_code=...&client_id=opencode-cli").
                QUrl verificationUrl(uri);
                if (verificationUrl.isRelative())
                    verificationUrl = QUrl(console).resolved(verificationUrl);
                if (!verificationUrl.isValid() || verificationUrl.host().isEmpty()
                    || (verificationUrl.scheme() != QLatin1String("https")
                        && verificationUrl.scheme() != QLatin1String("http"))) {
                    failBrowserLogin(providerId,
                                     QStringLiteral("Could not start OpenCode sign-in (invalid verification URL)"));
                    return;
                }
                m_browserDeviceCode = device;
                int interval = o.value(QStringLiteral("interval")).toInt(5);
                if (interval < 1)
                    interval = 5;
                int expires = o.value(QStringLiteral("expires_in")).toInt(900);
                if (expires <= 0)
                    expires = 900;
                m_browserExpiresAt = QDateTime::currentDateTimeUtc().addSecs(expires);
                if (qEnvironmentVariableIntValue("AIUM_OPENCODE_NO_BROWSER") != 1) {
                    if (!QDesktopServices::openUrl(verificationUrl)) {
                        failBrowserLogin(providerId, QStringLiteral("Could not open the system default browser for OpenCode sign-in"));
                        return;
                    }
                }
                m_browserTimer = new QTimer(this);
                m_browserTimer->setSingleShot(false);
                m_browserTimer->setInterval(interval * 1000);
                connect(m_browserTimer, &QTimer::timeout, this, [this, gen, providerId]() {
                    pollOpenCodeDevice(gen, providerId);
                });
                m_browserTimer->start();
            });
        return QStringLiteral("started");
    }

    if (providerType == QLatin1String("codex")) {
        QString authBase = QString::fromLocal8Bit(qgetenv("AIUM_CODEX_AUTH_URL")).trimmed();
        if (authBase.isEmpty())
            authBase = QStringLiteral("https://auth.openai.com/oauth/authorize");
        QString tokenUrl = QString::fromLocal8Bit(qgetenv("AIUM_CODEX_TOKEN_URL")).trimmed();
        if (tokenUrl.isEmpty())
            tokenUrl = QString::fromLatin1(CodexAuth::kTokenUrl);
        int requestedPort = qEnvironmentVariableIntValue("AIUM_CODEX_CALLBACK_PORT");
        if (requestedPort < 0 || requestedPort > 65535)
            requestedPort = 0;
        if (!m_browserHttp)
            m_browserHttp = std::make_unique<FormHttp>();

        QByteArray verifierBytes(64, 0);
        QByteArray stateBytes(32, 0);
        QRandomGenerator::system()->generate(verifierBytes.begin(), verifierBytes.end());
        QRandomGenerator::system()->generate(stateBytes.begin(), stateBytes.end());
        const QString verifier = b64url(verifierBytes);
        const QString state = b64url(stateBytes);
        const QString challenge = b64url(
            QCryptographicHash::hash(verifier.toLatin1(), QCryptographicHash::Sha256));

        // 1455 is the Codex CLI default callback port; 1457 is its registered fallback.
        QList<quint16> candidatePorts;
        if (requestedPort > 0)
            candidatePorts.append(quint16(requestedPort));
        else
            candidatePorts = {quint16(1455), quint16(1457)};
        QTcpServer *server = nullptr;
        quint16 boundPort = 0;
        for (const quint16 port : candidatePorts) {
            auto *candidate = new QTcpServer(this);
            if (candidate->listen(QHostAddress::LocalHost, port)) {
                server = candidate;
                boundPort = port;
                break;
            }
            candidate->deleteLater();
        }
        if (!server) {
            const QString ports = requestedPort > 0 ? QString::number(requestedPort)
                                                     : QStringLiteral("1455/1457");
            cleanupBrowserLogin();
            return QStringLiteral("ERROR: ChatGPT sign-in callback ports %1 are busy; close another Codex login and retry").arg(ports);
        }
        const QString redirectUri = QStringLiteral("http://localhost:%1/auth/callback").arg(boundPort);

        m_browserProviderId = providerId;
        m_browserMode = QStringLiteral("codex");
        m_browserVerifier = verifier;
        m_browserState = state;
        m_browserRedirectUri = redirectUri;
        m_browserTokenUrl = tokenUrl;
        m_browserServer = server;
        const int gen = ++m_browserGeneration;
        connect(m_browserServer, &QTcpServer::newConnection, this, [this, gen, providerId]() {
            while (m_browserServer && gen == m_browserGeneration
                   && m_browserServer->hasPendingConnections()) {
                QTcpSocket *sock = m_browserServer->nextPendingConnection();
                sock->setParent(this);
                auto process = [this, gen, providerId, sock]() {
                    if (sock->property("aiumHandled").toBool())
                        return;
                    QByteArray buf = sock->property("aium_buf").toByteArray();
                    buf.append(sock->readAll());
                    sock->setProperty("aium_buf", buf);
                    if (!buf.contains("\r\n\r\n") && buf.size() < 8192)
                        return;
                    sock->setProperty("aiumHandled", true);
                    handleCodexCallback(gen, providerId, buf, sock);
                };
                connect(sock, &QTcpSocket::readyRead, this, process);
                if (sock->bytesAvailable() > 0)
                    process();
                connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            }
        });
        QUrl authorize(authBase);
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("response_type"), QStringLiteral("code"));
        q.addQueryItem(QStringLiteral("client_id"), QStringLiteral("app_EMoamEEZ73f0CkXaXp7hrann"));
        q.addQueryItem(QStringLiteral("redirect_uri"), redirectUri);
        q.addQueryItem(QStringLiteral("scope"), QStringLiteral("openid profile email offline_access"));
        q.addQueryItem(QStringLiteral("code_challenge"), challenge);
        q.addQueryItem(QStringLiteral("code_challenge_method"), QStringLiteral("S256"));
        q.addQueryItem(QStringLiteral("state"), state);
        q.addQueryItem(QStringLiteral("prompt"), QStringLiteral("select_account"));
        q.addQueryItem(QStringLiteral("id_token_add_organizations"), QStringLiteral("true"));
        q.addQueryItem(QStringLiteral("codex_cli_simplified_flow"), QStringLiteral("true"));
        authorize.setQuery(q);
        m_browserTimer = new QTimer(this);
        m_browserTimer->setSingleShot(true);
        connect(m_browserTimer, &QTimer::timeout, this, [this, gen, providerId]() {
            if (gen != m_browserGeneration)
                return;
            failBrowserLogin(providerId, QStringLiteral("Codex sign-in timed out"));
        });
        m_browserTimer->start(180000);
        if (qEnvironmentVariableIntValue("AIUM_CODEX_NO_BROWSER") != 1) {
            if (!QDesktopServices::openUrl(authorize)) {
                cleanupBrowserLogin();
                return QStringLiteral("ERROR: could not open the system browser");
            }
        }
        return QStringLiteral("started");
    }
    return QStringLiteral("ERROR: no browser login for this provider");
}

void AppController::handleCodexCallback(int generation, const QString &providerId,
                                        const QByteArray &requestData, QTcpSocket *sock)
{
    if (generation != m_browserGeneration) {
        sock->close();
        return;
    }
    const int firstLineEnd = requestData.indexOf("\r\n");
    const QByteArray firstLine = firstLineEnd >= 0 ? requestData.left(firstLineEnd) : requestData;
    const QList<QByteArray> parts = firstLine.split(' ');
    const QString target = parts.size() >= 2 ? QString::fromUtf8(parts.at(1)) : QString();
    const QUrl cbUrl(QStringLiteral("http://localhost") + target);
    auto respond = [sock](const QByteArray &status, const QByteArray &html) {
        sock->write("HTTP/1.1 " + status + "\r\nContent-Type: text/html; charset=utf-8\r\n"
                    "Content-Length: " + QByteArray::number(html.size()) + "\r\nConnection: close\r\n\r\n" + html);
        sock->flush();
        sock->disconnectFromHost();
    };
    if (cbUrl.path() != QLatin1String("/auth/callback")) {
        respond("404 Not Found", "<html><body><p>Not found.</p></body></html>");
        return;
    }
    const QUrlQuery query(cbUrl);
    const QString state = query.queryItemValue(QStringLiteral("state"));
    if (state != m_browserState) {
        respond("400 Bad Request", "<html><body><p>Invalid sign-in state. Return to the app and try again.</p></body></html>");
        return;
    }
    const QString error = query.queryItemValue(QStringLiteral("error"));
    if (!error.isEmpty()) {
        respond("200 OK", "<html><body><h3>AI Usage Monitor</h3><p>Sign-in was cancelled or rejected. You can close this tab.</p></body></html>");
        sock->disconnectFromHost();
        failBrowserLogin(providerId, QStringLiteral("Codex sign-in was cancelled or rejected"));
        return;
    }
    const QString code = query.queryItemValue(QStringLiteral("code"));
    if (code.isEmpty()) {
        respond("400 Bad Request", "<html><body><p>Missing authorization code.</p></body></html>");
        failBrowserLogin(providerId, QStringLiteral("Codex sign-in did not return an authorization code"));
        return;
    }
    respond("200 OK", "<html><body><h3>AI Usage Monitor</h3><p>Sign-in complete. You can close this tab and return to the app.</p></body></html>");
    if (m_browserServer) {
        m_browserServer->close();
        m_browserServer->deleteLater();
        m_browserServer = nullptr;
    }
    if (m_browserTimer) {
        m_browserTimer->stop();
        m_browserTimer->deleteLater();
        m_browserTimer = nullptr;
    }
    exchangeCodexCode(generation, providerId, code);
}

void AppController::exchangeCodexCode(int generation, const QString &providerId, const QString &code)
{
    if (!m_browserHttp)
        m_browserHttp = std::make_unique<FormHttp>();
    const QString tokenUrl = m_browserTokenUrl;
    const QString redirectUri = m_browserRedirectUri;
    const QString verifier = m_browserVerifier;
    m_browserHttp->postForm(
        QUrl(tokenUrl),
        {{QStringLiteral("grant_type"), QStringLiteral("authorization_code")},
         {QStringLiteral("code"), code},
         {QStringLiteral("redirect_uri"), redirectUri},
         {QStringLiteral("client_id"), QStringLiteral("app_EMoamEEZ73f0CkXaXp7hrann")},
         {QStringLiteral("code_verifier"), verifier}},
        15000, [this, generation, providerId](const HttpResponse &resp) {
            if (generation != m_browserGeneration)
                return;
            const QJsonObject o = resp.json.object();
            const QString access = o.value(QStringLiteral("access_token")).toString().trimmed();
            if (!resp.ok() || access.isEmpty()) {
                QString codeName;
                if (o.value(QStringLiteral("error")).isString())
                    codeName = o.value(QStringLiteral("error")).toString();
                else if (o.value(QStringLiteral("error")).isObject())
                    codeName = o.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString();
                QString message = QStringLiteral("ChatGPT sign-in token exchange failed (HTTP %1)").arg(resp.status);
                if (!codeName.isEmpty())
                    message += QStringLiteral(": ") + codeName.left(80);
                if (resp.status == 0 && !resp.error.isEmpty())
                    message = QStringLiteral("Could not reach OpenAI sign-in service: ") + resp.error;
                failBrowserLogin(providerId, message);
                return;
            }
            const QString refresh = o.value(QStringLiteral("refresh_token")).toString().trimmed();
            const QString idToken = o.value(QStringLiteral("id_token")).toString().trimmed();
            QJsonObject authDoc = CodexAuth::makeAuthDocument(access, refresh, idToken);
            CodexAuth::TokenInfo info;
            QString parseErr;
            if (!CodexAuth::applyTokenResponse(authDoc, o, QDateTime::currentDateTimeUtc(), &info, &parseErr)) {
                authDoc = CodexAuth::makeAuthDocument(access, refresh, idToken);
                if (!CodexAuth::parseAuthDocument(authDoc, &info, &parseErr)) {
                    failBrowserLogin(providerId, QStringLiteral("ChatGPT sign-in response could not be parsed"));
                    return;
                }
            }
            const QString tokenJson = QString::fromUtf8(QJsonDocument(authDoc).toJson(QJsonDocument::Compact));
            QString res;
            QString err;
            if (m_useLocal && m_local) {
                res = m_local->setCodexAuth(providerId, tokenJson, &err);
                if (res != QLatin1String("stored"))
                    res = err.isEmpty() ? res : err;
            } else {
                res = daemonCall(QStringLiteral("setCodexAuth"), {providerId, tokenJson}, 5000);
            }
            if (res == QLatin1String("stored") || res.startsWith(QLatin1String("stored"))) {
                refreshSetupInfo();
                QTimer::singleShot(1200, this, &AppController::reload);
                finishBrowserLogin(providerId, QStringLiteral("Signed in to ChatGPT"));
            } else {
                failBrowserLogin(providerId, QStringLiteral("Could not save ChatGPT session: ") + res);
            }
        });
}

QString AppController::startCliLogin(const QString &providerType)
{
    QString exe;
    QStringList args;
    if (providerType == QLatin1String("antigravity")) {
        exe = Detection::findAntigravityCli();
        args = {QStringLiteral("login")};
    } else if (providerType == QLatin1String("codex")) {
        // ChatGPT / Codex always uses the native in-app browser PKCE flow (startBrowserLogin).
        return QStringLiteral("ERROR: ChatGPT sign-in must use the in-app browser flow");
    } else if (providerType == QLatin1String("claude-code")) {
        exe = QStandardPaths::findExecutable(QStringLiteral("claude"));
        args = {QStringLiteral("auth"), QStringLiteral("login"), QStringLiteral("--claudeai")};
    } else {
        return QStringLiteral("ERROR: no automated CLI login for this provider");
    }
    if (exe.isEmpty())
        return QStringLiteral("ERROR: CLI not installed");
    // Prefer a terminal window so interactive OAuth/browser sign-in is visible.
    const struct { const char *term; const char *mode; } terms[] = {
        {"konsole", "dash-e"}, {"x-terminal-emulator", "dash-e"},
        {"gnome-terminal", "double-dash"}, {"xterm", "dash-e"}};
    for (const auto &t : terms) {
        const QString term = QStandardPaths::findExecutable(QString::fromLatin1(t.term));
        if (term.isEmpty())
            continue;
        QStringList targs;
        if (QByteArray(t.mode) == "dash-e") {
            targs << QStringLiteral("-e") << exe << args;
        } else {
            targs << QStringLiteral("--") << exe << args;
        }
        if (QProcess::startDetached(term, targs))
            return QStringLiteral("started");
    }
    if (QProcess::startDetached(exe, args))
        return QStringLiteral("started");
    return QStringLiteral("ERROR: could not start login");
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
    if (m_useLocal && m_local) {
        QString error;
        if (!m_local->removeProviderSecret(providerId, &error))
            return QStringLiteral("ERROR: ") + (error.isEmpty() ? QStringLiteral("could not clear key") : error);
        return QStringLiteral("OK");
    }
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