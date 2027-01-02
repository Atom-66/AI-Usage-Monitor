import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import "helpers.js" as H

ApplicationWindow {
    id: window
    visible: !controller.startMinimized
    readonly property int availableWidth: Screen.desktopAvailableWidth > 0 ? Screen.desktopAvailableWidth : 1280
    readonly property int availableHeight: Screen.desktopAvailableHeight > 0 ? Screen.desktopAvailableHeight : 800
    width: Math.min(620, availableWidth - 24, Math.max(420, Math.round(availableWidth * 0.42)))
    height: Math.max(280, Math.min(820, availableHeight - 48, Math.round(availableHeight * 0.86)))
    minimumWidth: 300
    minimumHeight: 280
    title: t("appTitle")
    function currentScrollItem() {
        if (window.showWizard) return wizardView.scrollItem;
        if (window.selectedProvider.length > 0)
            return providerDetailLoader.item ? providerDetailLoader.item.scrollItem : null;
        if (window.view === 0) return usageView.scrollItem;
        if (window.view === 1) return subsView.scrollItem;
        if (window.view === 2) return histView.scrollItem;
        if (window.view === 3) return settingsView.currentScrollItem();
        return null;
    }
    function scrollCurrentPages(dir) {
        var f = currentScrollItem();
        if (!f) return;
        var step = Math.max(40, f.height * 0.85);
        var maxY = Math.max(0, f.contentHeight - f.height);
        f.contentY = Math.max(0, Math.min(maxY, f.contentY + dir * step));
    }
    function scrollCurrentLines(dir) {
        var f = currentScrollItem();
        if (!f) return;
        var maxY = Math.max(0, f.contentHeight - f.height);
        f.contentY = Math.max(0, Math.min(maxY, f.contentY + dir * 56));
    }
    Shortcut { sequence: "PgDown"; onActivated: window.scrollCurrentPages(1) }
    Shortcut { sequence: "PgUp"; onActivated: window.scrollCurrentPages(-1) }
    Shortcut { sequence: "Ctrl+Down"; onActivated: window.scrollCurrentLines(1) }
    Shortcut { sequence: "Ctrl+Up"; onActivated: window.scrollCurrentLines(-1) }
    color: theme.bg
    palette.window: theme.bg
    palette.windowText: theme.text
    palette.base: theme.card
    palette.alternateBase: theme.cardAlt
    palette.text: theme.text
    palette.button: theme.card
    palette.buttonText: theme.text
    palette.highlight: theme.accent
    palette.highlightedText: "#ffffff"
    palette.mid: theme.border
    palette.dark: theme.border
    palette.light: theme.cardAlt

    property var snap: ({})
    property var settings: ({})
    property var providerTypes: ({})
    property var setupInfo: ({})
    property var tr: ({})
    property bool showWizard: false
    property bool wizardFirstRun: false
    property bool installingComponent: false
    property string componentInstallMessage: ""
    property bool hermesLoginBusy: false
    property string hermesLoginMessage: ""
    property string cliLoginMessage: ""
    property var theme: ({
        bg: controller.darkMode ? "#101419" : "#f3f5f8",
        card: controller.darkMode ? "#1a2029" : "#ffffff",
        cardAlt: controller.darkMode ? "#202733" : "#f8fafc",
        border: controller.darkMode ? "#2c3644" : "#dfe5ec",
        text: controller.darkMode ? "#eef2f7" : "#1c2430",
        muted: controller.darkMode ? "#93a0b1" : "#627082",
        accent: "#2f9e8f",
        green: "#27ae60",
        yellow: "#f1c40f",
        orange: "#e67e22",
        red: "#e74c3c",
        track: controller.darkMode ? "#2b3543" : "#e2e8f0"
    })

    property int view: 0
    property string selectedProvider: ""
    property bool showRemaining: false
    property bool startupHandled: false
    property bool refreshing: false
    property bool loginBusy: false
    property string loginMessage: ""
    property string loginProviderId: ""
    property bool settingsSaving: false
    property string pendingDisconnectId: ""
    property bool statusIsError: false
    property bool statusIsProgress: false
    property bool snapshotError: false
    property int countdownTick: 0
    property int historyReloadKey: 0
    property int initialHistoryDays: controller.startupHistoryDays || 30
    property int countdownIntervalMs: 30000
    property bool stringsError: false

    function t(key) { return H.t(window.tr, key) }
    function setStatus(text, isError, isProgress) {
        var msg = text || "";
        statusMessage.text = msg;
        window.statusIsError = !!isError && msg.length > 0;
        window.statusIsProgress = !!isProgress && msg.length > 0;
    }
    function startBrowserLogin(providerId, providerType) {
        if (window.loginBusy && window.loginProviderId === providerId) return;
        window.loginProviderId = providerId;
        window.loginMessage = window.t("browserLoginWaiting");
        window.loginBusy = true;
        var res = controller.startBrowserLogin(providerId, providerType);
        if (String(res).indexOf("ERROR") === 0) {
            window.loginBusy = false;
            window.loginMessage = String(res).replace(/^ERROR:\s*/, "");
        }
    }
    function cancelBrowserLogin() {
        controller.cancelBrowserLogin();
        window.loginBusy = false;
        window.loginProviderId = "";
        window.loginMessage = "";
        window.setStatus("", false);
    }
    function bringToFront() {
        if (!window.visible) window.show();
        if (window.visibility === Window.Minimized) window.showNormal();
        window.raise();
        window.requestActivate();
    }
    function reloadSnapshot() {
        var parsed = null;
        try {
            parsed = JSON.parse(controller.snapshotJson || "{}");
        } catch (e) {
            parsed = null;
        }
        if (!parsed || typeof parsed !== "object" || Array.isArray(parsed)) {
            // Keep the previous snapshot so a corrupt cache cannot blank the whole view.
            window.snapshotError = true;
            window.setStatus(window.t("snapshotInvalid"), true);
            return;
        }
        if (window.snapshotError) {
            window.snapshotError = false;
            if (statusMessage.text === window.t("snapshotInvalid"))
                window.setStatus("", false);
        }
        window.snap = parsed;
        window.settings = parsed.settings || {};
        try {
            var types = JSON.parse(controller.providerTypesJson || "{}");
            if (types && typeof types === "object" && !Array.isArray(types))
                window.providerTypes = types;
        } catch (e2) {
            // Keep the previous provider types on a malformed payload.
        }
        window.showRemaining = window.settings.showRemaining === true;
        if (!window.startupHandled) {
            window.startupHandled = true;
            var sv = controller.startupView;
            if (sv === "subscriptions") window.view = 1;
            else if (sv === "history") window.view = 2;
            else if (sv === "settings") window.view = 3;
            if (controller.startupProvider)
                window.selectedProvider = controller.startupProvider;
            var sv = controller.startupView;
            var debugView = (sv === "usage" || sv === "subscriptions" || sv === "history" || sv === "settings");
            if (sv === "wizard" || controller.startupWizard) {
                window.wizardFirstRun = (window.settings.onboardingComplete !== true);
                window.showWizard = true;
            } else if (window.settings.onboardingComplete !== true && window.configuredCount() === 0 && !debugView) {
                window.wizardFirstRun = true;
                window.showWizard = true;
            }
        }
    }
    function reloadStrings() {
        var parsed = null;
        try {
            parsed = JSON.parse(controller.stringsJson || "{}");
        } catch (e) {
            parsed = null;
        }
        if (parsed && typeof parsed === "object" && !Array.isArray(parsed) && Object.keys(parsed).length > 0) {
            window.tr = parsed;
            window.stringsError = false;
        } else {
            // Keep the previous translation table; never throw into the event loop.
            window.stringsError = true;
        }
    }
    function reloadSetupInfo() {
        try {
            window.setupInfo = JSON.parse(controller.setupInfoJson || "{}");
        } catch (e) {
            window.setupInfo = {};
        }
    }
    function configuredCount() {
        return H.configuredProviders((window.snap && window.snap.providers) ? window.snap.providers : []).length;
    }
    function patchSettings(mutator) {
        var s = JSON.parse(JSON.stringify(window.settings || {}));
        mutator(s);
        window.settingsSaving = true;
        window.setStatus(window.t("savingSettings"), false, true);
        controller.saveSettings(JSON.stringify(s));
    }
    Timer {
        id: refreshGuard
        interval: 10000
        onTriggered: window.refreshing = false
    }
    function beginRefresh() {
        if (window.refreshing) return;
        window.refreshing = true;
        refreshGuard.restart();
        controller.refreshAll();
    }
    function toggleRemaining() {
        window.showRemaining = !window.showRemaining;
        patchSettings(function (s) { s.showRemaining = window.showRemaining; });
    }
    function hideLimit(providerId, limitId, hide) {
        patchSettings(function (s) {
            var arr = s.providers || [];
            for (var i = 0; i < arr.length; ++i) {
                if (arr[i].id === providerId) {
                    var hidden = arr[i].hiddenLimits || [];
                    if (hide) {
                        if (hidden.indexOf(limitId) < 0) hidden.push(limitId);
                    } else {
                        hidden = hidden.filter(function (x) { return x !== limitId; });
                    }
                    arr[i].hiddenLimits = hidden;
                }
            }
        });
    }
    function saveProviderPatch(providerId, patch) {
        patchSettings(function (s) {
            var arr = s.providers || [];
            for (var i = 0; i < arr.length; ++i) {
                if (arr[i].id === providerId) {
                    for (var k in patch) arr[i][k] = patch[k];
                }
            }
        });
    }

    Connections {
        target: controller
        function onSnapshotChanged() {
            window.reloadSnapshot();
            window.reloadSetupInfo();
            if (window.refreshing) {
                window.refreshing = false;
                refreshGuard.stop();
            }
        }
        function onStringsChanged() { window.reloadStrings(); }
        function onSetupInfoChanged() { window.reloadSetupInfo(); }
        function onSettingsSaveFinished(success, message) {
            window.settingsSaving = false;
            window.setStatus(success ? window.t("settingsSaved") : message, !success);
        }
        function onSecretOperationFinished(operation, providerId, success, message) {
            if (operation === "setSecret") {
                var msg = success ? window.t("keyStored") : message;
                if (!settingsView.pendingSaveAndTest) {
                    settingsView.secretStatus = msg;
                    settingsView.secretStatusIsError = !success;
                }
                window.setStatus(msg, !success);
            } else if (operation === "clearSecret") {
                var msg = success ? window.t("keyCleared") : message;
                settingsView.secretStatus = msg;
                settingsView.secretStatusIsError = !success;
                window.setStatus(msg, !success);
                if (window.pendingDisconnectId === providerId) {
                    var id = window.pendingDisconnectId;
                    window.pendingDisconnectId = "";
                    if (success) window.saveProviderPatch(id, { enabled: false });
                }
            } else if (operation === "useExistingAuth") {
                var msg = success ? window.t("existingAuthUsed") : window.t("existingAuthFailed");
                settingsView.secretStatus = msg;
                settingsView.secretStatusIsError = !success;
                window.setStatus(msg, !success);
                if (success) controller.refreshSetupInfo();
            } else if (operation === "disconnectProvider") {
                var msg = success ? window.t("keyCleared") : message;
                settingsView.secretStatus = msg;
                settingsView.secretStatusIsError = !success;
                window.setStatus(msg, !success);
            }
        }
        function onProviderOperationFinished(operation, providerId, success, message) {
            if (operation === "refreshProvider") {
                settingsView.testing = false;
                var msg = success
                        ? (message.indexOf("rate limited") >= 0 ? message : window.t("connectionTestStarted"))
                        : message;
                settingsView.secretStatus = msg;
                settingsView.secretStatusIsError = !success;
                window.setStatus(msg, !success, false);
            } else {
                window.setStatus(message, !success);
            }
        }
        function onDaemonError(operation, message) {
            window.setStatus(message, true);
        }
        function onComponentInstallFinished(success, message) {
            window.installingComponent = false;
            window.componentInstallMessage = success ? H.t(window.tr, "wizardInstallDone") : (H.t(window.tr, "wizardInstallFailed") + (message ? ": " + message : ""));
            controller.refreshSetupInfo();
        }
        function onHermesLoginFinished(success, message) {
            window.hermesLoginBusy = false;
            window.hermesLoginMessage = success ? H.t(window.tr, "hermesLoginSuccess") : (H.t(window.tr, "hermesLoginFailed") + (message ? ": " + message : ""));
            window.setStatus(window.hermesLoginMessage, !success);
        }
        function onLoginFinished(success, providerId, message) {
            window.loginBusy = false;
            window.loginProviderId = providerId;
            window.loginMessage = success ? window.t("browserLoginSuccess")
                                           : (message && message.length ? message : window.t("browserLoginFailed"));
            controller.reload();
            controller.refreshProvider(providerId);
        }
        function onThemeChanged() { /* palette bindings update automatically */ }
        function onShowWindowRequested() {
            window.historyReloadKey += 1;
            window.bringToFront();
        }
        function onSettingsRequested(section, advanced, providerId) {
            window.historyReloadKey += 1;
            window.reloadSnapshot();
            window.showWizard = false;
            window.selectedProvider = "";
            window.view = 3;
            settingsView.activateSettings(section, advanced, providerId);
            window.bringToFront();
        }
        function onWizardRequested() {
            window.reloadSnapshot();
            window.wizardFirstRun = (window.settings.onboardingComplete !== true);
            window.showWizard = true;
            window.bringToFront();
        }
    }

    Component.onCompleted: {
        reloadStrings();
        reloadSnapshot();
        reloadSetupInfo();
    }

    Timer {
        interval: window.countdownIntervalMs
        running: true
        repeat: true
        onTriggered: {
            // Repaint countdown labels without contacting any API.
            window.countdownTick += 1;
        }
    }

    header: Rectangle {
        color: theme.card
        implicitHeight: 58
        border.color: theme.border
        border.width: 1
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: window.width < 380 ? 10 : 14
            anchors.rightMargin: window.width < 380 ? 6 : 10
            spacing: window.width < 380 ? 4 : 8
            Image {
                source: "qrc:/assets/icons/ai-usage-monitor.svg"
                Layout.preferredWidth: window.width < 380 ? 26 : 30
                Layout.preferredHeight: window.width < 380 ? 26 : 30
                sourceSize.width: 64
                sourceSize.height: 64
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Label {
                    Layout.fillWidth: true
                    text: t("appTitle")
                    color: theme.text
                    font.pixelSize: window.width < 380 ? 13 : 15
                    font.bold: true
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    text: window.selectedProvider.length > 0 ? t("providerDetails") : (controller.daemonConnected ? t("daemonConnected") : t("standaloneMode"))
                    color: theme.muted
                    font.pixelSize: window.width < 380 ? 10 : 11
                    elide: Text.ElideRight
                }
            }
            ToolButton {
                text: "✨"
                font.pixelSize: 15
                implicitWidth: 28
                implicitHeight: 28
                padding: 2
                ToolTip.visible: hovered
                ToolTip.text: t("setupWizard")
                onClicked: { window.wizardFirstRun = false; window.showWizard = true; }
            }
            ToolButton {
                id: refreshButton
                enabled: !window.refreshing
                implicitWidth: 28
                implicitHeight: 28
                padding: 2
                ToolTip.visible: hovered
                ToolTip.text: window.refreshing ? t("refreshing") : t("refresh")
                contentItem: Item {
                    Label {
                        anchors.centerIn: parent
                        visible: !window.refreshing
                        text: "↻"
                        color: window.theme.text
                        font.pixelSize: 19
                    }
                    BusyIndicator {
                        anchors.centerIn: parent
                        visible: window.refreshing
                        running: window.refreshing
                        width: 22
                        height: 22
                    }
                }
                onClicked: window.beginRefresh()
            }
            ToolButton {
                text: "⚙"
                font.pixelSize: 17
                implicitWidth: 28
                implicitHeight: 28
                padding: 2
                ToolTip.visible: hovered
                ToolTip.text: t("settings")
                onClicked: { window.selectedProvider = ""; window.view = 3; }
            }
        }
    }

    footer: Rectangle {
        color: theme.card
        implicitHeight: 38
        border.color: theme.border
        border.width: 1
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            Label {
                text: t("lastSync") + ": " + (window.snap.lastSync ? H.formatAgo(window.snap.lastSync) + " " + t("ago") : t("never"))
                color: theme.muted
                font.pixelSize: 11
            }
            Item { Layout.fillWidth: true }
            Label {
                id: statusMessage
                objectName: "statusMessageLabel"
                text: ""
                color: text.length === 0 ? theme.muted
                       : window.statusIsError ? theme.red
                       : window.statusIsProgress ? theme.muted : theme.green
                font.pixelSize: 11
                elide: Text.ElideMiddle
                Layout.maximumWidth: Math.min(230, window.width * 0.45)
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        TabBar {
            id: tabs
            Layout.fillWidth: true
            currentIndex: window.view
            onCurrentIndexChanged: { window.view = currentIndex; window.selectedProvider = ""; }
            Repeater {
                model: ["usageTab", "subscriptionsTab", "historyTab", "settingsTab"]
                TabButton {
                    width: window.width / 4
                    text: window.t(modelData)
                    contentItem: Text {
                        text: window.t(modelData)
                        color: tabs.currentIndex === index ? window.theme.text : window.theme.muted
                        font.bold: tabs.currentIndex === index
                        font.pixelSize: window.width < 400 ? 10 : 12
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }
                }
            }
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: window.view

            UsageView {
                id: usageView
                theme: window.theme
                strings: window.tr
                providers: window.snap.providers || []
                settings: window.settings
                showRemaining: window.showRemaining
                countdownTick: window.countdownTick
                onToggleRemaining: window.toggleRemaining()
                onProviderSelected: function (id) { window.selectedProvider = id; }
                onAddProviderRequested: { window.wizardFirstRun = false; window.showWizard = true; }
                onOpenSettingsRequested: { window.selectedProvider = ""; window.view = 3; }
            }

            SubscriptionsView {
                id: subsView
                theme: window.theme
                strings: window.tr
                settings: window.settings
                providers: window.snap.providers || []
                subscriptions: window.snap.subscriptions || ({})
                onUpdateProvider: function (id, patch) { window.saveProviderPatch(id, patch); }
            }

            HistoryView {
                id: histView
                theme: window.theme
                strings: window.tr
                settings: window.settings
                days: window.initialHistoryDays
                reloadKey: window.historyReloadKey
                active: window.view === 2 && window.selectedProvider.length === 0 && !window.showWizard
            }

            SettingsView {
                id: settingsView
                theme: window.theme
                strings: window.tr
                settings: window.settings
                providersData: window.snap.providers || []
                providerTypes: window.providerTypes
                setupInfo: window.setupInfo
                appVersion: controller.appVersion
                daemonConnected: controller.daemonConnected
                installMessage: window.componentInstallMessage
                installing: window.installingComponent
                cliLoginMessage: window.cliLoginMessage
                hermesLoginBusy: window.hermesLoginBusy
                hermesLoginMessage: window.hermesLoginMessage
                initialSection: controller.startupSettingsSection
                initialAdvanced: controller.startupSettingsAdvanced
                initialProvider: controller.startupSettingsProvider
                loginBusy: window.loginBusy
                loginMessage: window.loginMessage
                loginProviderId: window.loginProviderId
                onBrowserLoginRequested: function (id, type) { window.startBrowserLogin(id, type) }
                onCancelLoginRequested: { window.cancelBrowserLogin() }
                onOpenSubscriptionsRequested: { window.selectedProvider = ""; window.view = 1 }
                onSaveSettings: function (obj) {
                    window.settingsSaving = true;
                    window.setStatus(t("savingSettings"), false, true);
                    controller.saveSettings(JSON.stringify(obj));
                }
                onAddProvider: function (type) {
                    controller.addProvider(type);
                }
                onRemoveProvider: function (id) {
                    controller.removeProvider(id);
                }
                onSetSecret: function (id, secret) {
                    settingsView.secretStatus = t("savingKey");
                    window.setStatus(t("savingKey"), false, true);
                    controller.setSecret(id, secret);
                }
                onClearSecret: function (id) {
                    settingsView.secretStatus = t("testingConnection");
                    controller.clearSecret(id);
                }
                onTestProvider: function (id) {
                    settingsView.secretStatus = t("testingConnection");
                    settingsView.testing = true;
                    controller.refreshProvider(id);
                }
                onUseExistingAuth: function (id) {
                    settingsView.secretStatus = t("testingConnection");
                    settingsView.testing = true;
                    controller.useExistingAuth(id);
                }
                onInstallComponent: function (component) {
                    window.installingComponent = true;
                    window.componentInstallMessage = "";
                    var res = controller.installComponent(component);
                    if (res.indexOf("ERROR") === 0) {
                        window.installingComponent = false;
                        window.setStatus(res, true);
                        settingsView.secretStatus = res;
                    }
                }
                onLoginProvider: function (type) {
                    window.cliLoginMessage = t("waitingAuth");
                    var res = controller.startCliLogin(type);
                    var error = res.indexOf("ERROR") === 0;
                    window.setStatus(error ? res : t("waitingAuth"), error, !error);
                    settingsView.secretStatus = statusMessage.text;
                }
                onHermesBrowserLogin: function (id, url) {
                    window.hermesLoginBusy = true;
                    window.hermesLoginMessage = t("hermesLoginWaiting");
                    var res = controller.startHermesLogin(id, url);
                    if (res.indexOf("ERROR") === 0) {
                        window.hermesLoginBusy = false;
                        window.hermesLoginMessage = res;
                        window.setStatus(res, true);
                    }
                }
                onDisconnectProvider: function (id) {
                    settingsView.secretStatus = t("testingConnection");
                    window.pendingDisconnectId = id;
                    controller.clearSecret(id);
                }
            }
        }
    }

    Loader {
        id: providerDetailLoader
        anchors.fill: parent
        active: window.selectedProvider.length > 0
        z: 50
        sourceComponent: Component {
            ProviderDetail {
                theme: window.theme
                strings: window.tr
                settings: window.settings
                provider: {
                    var list = window.snap.providers || [];
                    for (var i = 0; i < list.length; ++i)
                        if (list[i].id === window.selectedProvider) return list[i];
                    return ({});
                }
                showRemaining: window.showRemaining
                countdownTick: window.countdownTick
                loginBusy: window.loginBusy
                loginProviderId: window.loginProviderId
                loginMessage: window.loginMessage
                onToggleRemaining: window.toggleRemaining()
                onBack: window.selectedProvider = ""
                onHideLimit: function (limitId, hide) { window.hideLimit(window.selectedProvider, limitId, hide); }
                onEditSubscription: function (id) {
                    window.selectedProvider = "";
                    window.view = 1;
                }
                onLoginRequested: function (id, type) { window.startBrowserLogin(id, type) }
                onCancelLoginRequested: { window.cancelBrowserLogin() }
                onConfigureRequested: function (id) {
                    window.selectedProvider = "";
                    window.view = 3;
                    settingsView.openProvider(id);
                }
            }
        }
    }
    WizardView {
        id: wizardView
        anchors.fill: parent
        z: 100
        visible: window.showWizard
        theme: window.theme
        strings: window.tr
        settings: window.settings
        providerTypes: window.providerTypes
        providersData: window.snap.providers || []
        setupInfo: window.setupInfo
        installing: window.installingComponent
        installMessage: window.componentInstallMessage
        hermesLoginBusy: window.hermesLoginBusy
        hermesLoginMessage: window.hermesLoginMessage
        cliLoginMessage: window.cliLoginMessage
        loginBusy: window.loginBusy
        loginMessage: window.loginMessage
        loginProviderId: window.loginProviderId
        onBrowserLoginRequested: function (id, type) { window.startBrowserLogin(id, type) }
        firstRun: window.wizardFirstRun
        onSaveSettings: function (obj) {
            window.setStatus(t("savingSettings"), false, true);
            controller.saveSettings(JSON.stringify(obj));
        }
        onSetSecret: function (id, secret) {
            window.setStatus(t("savingKey"), false, true);
            controller.setSecret(id, secret);
        }
        onTestProvider: function (id) { controller.refreshProvider(id); }
        onUseExistingAuth: function (id) { controller.useExistingAuth(id); }
        onInstallComponent: function (component) {
            window.installingComponent = true;
            window.componentInstallMessage = "";
            controller.installComponent(component);
        }
        onLoginProvider: function (type) {
            window.cliLoginMessage = t("waitingAuth");
            var res = controller.startCliLogin(type);
            if (res.indexOf("ERROR") === 0) window.cliLoginMessage = res;
        }
        onHermesBrowserLogin: function (id, url) {
            window.hermesLoginBusy = true;
            window.hermesLoginMessage = t("hermesLoginWaiting");
            var res = controller.startHermesLogin(id, url);
            if (res.indexOf("ERROR") === 0) {
                window.hermesLoginBusy = false;
                window.hermesLoginMessage = res;
            }
        }
        onRefreshSetupInfo: function () { controller.refreshSetupInfo(); }
        onFinishedSetup: {
            window.showWizard = false;
            window.reloadSnapshot();
        }
        onCancelled: {
            window.showWizard = false;
            if (window.wizardFirstRun) {
                window.patchSettings(function (s) { s.onboardingComplete = true; });
            }
        }
    }
}
