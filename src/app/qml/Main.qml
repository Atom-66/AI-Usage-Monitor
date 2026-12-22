import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import "helpers.js" as H

ApplicationWindow {
    id: window
    visible: !controller.startMinimized
    width: 440
    height: 760
    minimumWidth: 380
    minimumHeight: 540
    title: t("appTitle")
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
    property var tr: ({})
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

    function t(key) { return H.t(window.tr, key) }
    function reloadSnapshot() {
        var parsed = JSON.parse(controller.snapshotJson || "{}");
        window.snap = parsed;
        window.settings = parsed.settings || {};
        window.providerTypes = JSON.parse(controller.providerTypesJson || "{}");
        window.showRemaining = window.settings.showRemaining === true;
        if (!window.startupHandled) {
            window.startupHandled = true;
            var sv = controller.startupView;
            if (sv === "subscriptions") window.view = 1;
            else if (sv === "history") window.view = 2;
            else if (sv === "settings") window.view = 3;
            if (controller.startupProvider)
                window.selectedProvider = controller.startupProvider;
        }
    }
    function reloadStrings() {
        window.tr = JSON.parse(controller.stringsJson || "{}");
    }
    function patchSettings(mutator) {
        var s = JSON.parse(JSON.stringify(window.settings || {}));
        mutator(s);
        var res = controller.saveSettings(JSON.stringify(s));
        if (res !== "OK" && res !== "")
            statusMessage.text = res;
        else
            statusMessage.text = "";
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
        function onSnapshotChanged() { window.reloadSnapshot(); }
        function onStringsChanged() { window.reloadStrings(); }
        function onThemeChanged() { /* palette bindings update automatically */ }
        function onShowWindowRequested() {
            window.show();
            window.raise();
            window.requestActivate();
        }
    }

    Component.onCompleted: {
        reloadSnapshot();
        reloadStrings();
    }

    Timer {
        interval: 30000
        running: true
        repeat: true
        onTriggered: {
            // Repaint countdown labels without contacting any API.
            countdownTick += 1;
        }
    }
    property int countdownTick: 0

    header: Rectangle {
        color: theme.card
        implicitHeight: 58
        border.color: theme.border
        border.width: 1
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 14
            anchors.rightMargin: 10
            spacing: 8
            Image {
                source: "qrc:/assets/icons/ai-usage-monitor.svg"
                Layout.preferredWidth: 30
                Layout.preferredHeight: 30
                sourceSize.width: 64
                sourceSize.height: 64
            }
            ColumnLayout {
                spacing: 0
                Label {
                    text: t("appTitle")
                    color: theme.text
                    font.pixelSize: 15
                    font.bold: true
                }
                Label {
                    text: window.selectedProvider.length > 0 ? t("providerDetails") : (controller.daemonConnected ? t("daemonConnected") : t("standaloneMode"))
                    color: theme.muted
                    font.pixelSize: 11
                }
            }
            Item { Layout.fillWidth: true }
            ToolButton {
                text: "↻"
                font.pixelSize: 19
                ToolTip.visible: hovered
                ToolTip.text: t("refresh")
                onClicked: controller.refreshAll()
            }
            ToolButton {
                text: "⚙"
                font.pixelSize: 17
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
                text: ""
                color: theme.orange
                font.pixelSize: 11
                elide: Text.ElideMiddle
                Layout.maximumWidth: 230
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
                    text: window.t(modelData)
                    contentItem: Text {
                        text: window.t(modelData)
                        color: tabs.currentIndex === index ? window.theme.text : window.theme.muted
                        font.bold: tabs.currentIndex === index
                        font.pixelSize: 12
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
                theme: window.theme
                strings: window.tr
                providers: window.snap.providers || []
                settings: window.settings
                showRemaining: window.showRemaining
                onToggleRemaining: window.toggleRemaining()
                onProviderSelected: function (id) { window.selectedProvider = id; }
            }

            SubscriptionsView {
                theme: window.theme
                strings: window.tr
                settings: window.settings
                providers: window.snap.providers || []
                subscriptions: window.snap.subscriptions || ({})
                onUpdateProvider: function (id, patch) { window.saveProviderPatch(id, patch); }
            }

            HistoryView {
                theme: window.theme
                strings: window.tr
                historyLoader: function (days) { return JSON.parse(controller.history(days) || "{}"); }
                settings: window.settings
            }

            SettingsView {
                theme: window.theme
                strings: window.tr
                settings: window.settings
                providersData: window.snap.providers || []
                providerTypes: window.providerTypes
                diagnosticsLoader: function () { return controller.diagnostics(); }
                onSaveSettings: function (obj) {
                    var res = controller.saveSettings(JSON.stringify(obj));
                    statusMessage.text = res === "OK" ? "" : res;
                }
                onAddProvider: function (type) {
                    var res = controller.addProvider(type);
                    statusMessage.text = res.indexOf("ERROR") === 0 ? res : "";
                }
                onRemoveProvider: function (id) { controller.removeProvider(id); }
                onSetSecret: function (id, secret) {
                    statusMessage.text = controller.setSecret(id, secret);
                }
                onClearSecret: function (id) { controller.clearSecret(id); }
                onRunDiagnostics: function () { return controller.diagnostics(); }
            }
        }
    }

    Loader {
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
                onToggleRemaining: window.toggleRemaining()
                onBack: window.selectedProvider = ""
                onHideLimit: function (limitId, hide) { window.hideLimit(window.selectedProvider, limitId, hide); }
                onEditSubscription: function (id) {
                    window.selectedProvider = "";
                    window.view = 1;
                }
            }
        }
    }
}
