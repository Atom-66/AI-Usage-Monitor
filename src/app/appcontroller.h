#pragma once

#include "core/monitor.h"
#include "core/httpclient.h"

#include <QMenu>
#include <QObject>
#include <QSystemTrayIcon>
#include <QTimer>
#include <functional>
#include <memory>

class QProcess;
class QTcpServer;

namespace aium {

class FormHttp;

class AppController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString snapshotJson READ snapshotJson NOTIFY snapshotChanged)
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(QString stringsJson READ stringsJson NOTIFY stringsChanged)
    Q_PROPERTY(QString providerTypesJson READ providerTypesJson NOTIFY snapshotChanged)
    Q_PROPERTY(bool darkMode READ darkMode NOTIFY themeChanged)
    Q_PROPERTY(bool daemonConnected READ daemonConnected NOTIFY connectionChanged)
    Q_PROPERTY(QString setupInfoJson READ setupInfoJson NOTIFY setupInfoChanged)
    Q_PROPERTY(QString startupView READ startupView CONSTANT)
    Q_PROPERTY(int startupHistoryDays READ startupHistoryDays CONSTANT)
    Q_PROPERTY(QString startupProvider READ startupProvider CONSTANT)
    Q_PROPERTY(bool startMinimized READ startMinimized CONSTANT)
    Q_PROPERTY(bool startupWizard READ startupWizard CONSTANT)
    Q_PROPERTY(int startupSettingsSection READ startupSettingsSection CONSTANT)
    Q_PROPERTY(bool startupSettingsAdvanced READ startupSettingsAdvanced CONSTANT)
    Q_PROPERTY(QString startupSettingsProvider READ startupSettingsProvider CONSTANT)

public:
    explicit AppController(QObject *parent = nullptr);
    ~AppController() override;

    QString snapshotJson() const { return m_snapshotJson; }
    QString appVersion() const { return QStringLiteral(AIUM_VERSION); }
    QString setupInfoJson() const { return m_setupInfoJson; }
    QString stringsJson() const { return m_stringsJson; }
    QString providerTypesJson() const;
    bool darkMode() const;
    bool daemonConnected() const { return m_daemonConnected; }
    QString startupView() const;
    int startupHistoryDays() const;
    QString startupProvider() const;
    bool startMinimized() const;
    bool startupWizard() const;
    int startupSettingsSection() const;
    bool startupSettingsAdvanced() const;
    QString startupSettingsProvider() const;
    QStringList trayMenuLabels() const;
    QString trayToolTipText() const { return m_trayTooltip; }
    void activateFromCommandLine(const QStringList &args);

    Q_INVOKABLE void reload();
    Q_INVOKABLE void refreshAll();
    Q_INVOKABLE void refreshProvider(const QString &id);
    Q_INVOKABLE void saveSettings(const QString &settingsJson);
    Q_INVOKABLE void addProvider(const QString &type);
    Q_INVOKABLE void removeProvider(const QString &id);
    Q_INVOKABLE void refreshSetupInfo();
    Q_INVOKABLE void useExistingAuth(const QString &providerId);
    Q_INVOKABLE void disconnectProvider(const QString &providerId);
    Q_INVOKABLE QString installComponent(const QString &component);
    Q_INVOKABLE QString startCliLogin(const QString &providerType);
    Q_INVOKABLE QString startHermesLogin(const QString &providerId, const QString &baseUrl);
    Q_INVOKABLE QString startBrowserLogin(const QString &providerId, const QString &providerType);
    Q_INVOKABLE void cancelBrowserLogin();
    Q_INVOKABLE void setSecret(const QString &providerId, const QString &secret);
    Q_INVOKABLE void clearSecret(const QString &providerId);
    Q_INVOKABLE void history(int days);
    Q_INVOKABLE void diagnostics();
    Q_INVOKABLE void exportHistory(int days, const QString &path);
    Q_INVOKABLE void exportHistoryDefault(int days);
    Q_INVOKABLE void triggerTrayActivation();

signals:
    void snapshotChanged();
    void stringsChanged();
    void themeChanged();
    void connectionChanged();
    void showWindowRequested();
    void setupInfoChanged();
    void componentInstallFinished(bool success, const QString &message);
    void hermesLoginFinished(bool success, const QString &message);
    void loginFinished(bool success, const QString &providerId, const QString &message);
    void settingsRequested(int section, bool advanced, const QString &providerId);
    void wizardRequested();
    void historyReady(int days, const QString &json, const QString &error);
    void diagnosticsReady(const QString &json, const QString &error);
    void exportHistoryFinished(bool success, const QString &message);
    void settingsSaveFinished(bool success, const QString &message);
    void secretOperationFinished(const QString &operation, const QString &providerId, bool success,
                                 const QString &message);
    void providerOperationFinished(const QString &operation, const QString &providerId, bool success,
                                   const QString &message);
    void daemonError(const QString &operation, const QString &message);

private slots:
    void onSnapshotChanged();
    void onDaemonSnapshotSignal();

private:
    using DaemonCallback = std::function<void(const QString &result, const QString &error)>;
    void connectToBackend();
    void startLocalBackend();
    void daemonCallAsync(const QString &method, const QVariantList &args, int timeoutMs, DaemonCallback callback);
    void storeSecretAsync(const QString &providerId, const QString &secret,
                          std::function<void(bool success, const QString &message)> callback);
    void setProviderBaseUrlAsync(const QString &providerId, const QString &baseUrl,
                                 std::function<void(bool success)> callback);
    void beginHermesLogin(const QString &providerId, const QString &baseUrl);
    void loadStrings(const QString &language);
    void syncAutostart(bool enabled);
    void updateTray();
    void retranslateTray();
    void cleanupHermesLogin();
    void failHermesLogin(const QString &message);
    void handleHermesCallback(const QByteArray &requestData);
    void exchangeHermesCode(const QString &code);
    void cleanupBrowserLogin();
    void failBrowserLogin(const QString &providerId, const QString &message);
    void finishBrowserLogin(const QString &providerId, const QString &message);
    QString providerConsoleUrl(const QString &providerId) const;
    void pollOpenCodeDevice(int generation, const QString &providerId);
    void exchangeCodexCode(int generation, const QString &providerId, const QString &code);
    void handleCodexCallback(int generation, const QString &providerId, const QByteArray &requestData,
                             QTcpSocket *sock);
    QString currentSettingsLanguage() const;
    static QString cliOptionValue(const QStringList &args, const QString &name);

    QString m_snapshotJson;
    QString m_setupInfoJson;
    QString m_stringsJson;
    QString m_language = "en";
    bool m_daemonConnected = false;
    bool m_useLocal = false;
    bool m_daemonSignalConnected = false;
    bool m_stringsLoaded = false;
    std::unique_ptr<Monitor> m_local;
    QSystemTrayIcon *m_tray = nullptr;
    QProcess *m_installProcess = nullptr;
    QTcpServer *m_oauthServer = nullptr;
    QTimer *m_oauthTimer = nullptr;
    HttpClient m_oauthHttp;
    QString m_oauthBaseUrl;
    QString m_oauthProviderId;
    QString m_oauthVerifier;
    QString m_oauthState;
    std::unique_ptr<FormHttp> m_browserHttp;
    QTimer *m_browserTimer = nullptr;
    QTcpServer *m_browserServer = nullptr;
    int m_browserGeneration = 0;
    bool m_browserPolling = false;
    QString m_browserProviderId;
    QString m_browserMode;
    QString m_browserConsoleUrl;
    QString m_browserDeviceCode;
    QDateTime m_browserExpiresAt;
    QString m_browserVerifier;
    QString m_browserState;
    QString m_browserRedirectUri;
    QString m_browserTokenUrl;
    QMenu *m_menu = nullptr;
    QAction *m_openAction = nullptr;
    QAction *m_refreshAction = nullptr;
    QAction *m_quitAction = nullptr;
    QString m_trayTooltip;
};

} // namespace aium