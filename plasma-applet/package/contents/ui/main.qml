import QtQuick
import QtQuick.Layouts
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.plasmoid
import org.kde.plasma.components as PlasmaComponents3
import org.kde.plasma.plasma5support as P5Support
import org.kde.kirigami as Kirigami

PlasmoidItem {
    id: root

    property var snapshot: ({})
    property var providers: []
    property string selectedId: ""
    property int countdownTick: 0
    property bool globalShowRemaining: false
    property string lastCommand: "aium-ctl snapshot --json"

    preferredRepresentation: compactRepresentation
    Plasmoid.status: Plasmoid.configuration.pinned ? PlasmaCore.Types.ActiveStatus : PlasmaCore.Types.PassiveStatus

    function t(en, pl) { return Qt.locale().name.toLowerCase().indexOf("pl") >= 0 ? pl : en }

    function refreshData() {
        source.disconnectSource(lastCommand);
        source.connectSource(lastCommand);
    }

    function parseSnapshot(text) {
        try {
            var obj = JSON.parse(text);
            if (!obj || !obj.providers) return;
            root.snapshot = obj;
            root.providers = obj.providers;
            root.globalShowRemaining = obj.settings ? (obj.settings.showRemaining === true) : false;
        } catch (e) {
            // Keep the previous snapshot on parse errors.
        }
    }

    function colorFor(percent) {
        var s = root.snapshot && root.snapshot.settings ? root.snapshot.settings : {};
        var warn = s.warnThreshold || 60;
        var high = s.highThreshold || 80;
        var crit = s.criticalThreshold || 95;
        if (percent >= crit) return Kirigami.Theme.negativeTextColor;
        if (percent >= high) return "#e67e22";
        if (percent >= warn) return Kirigami.Theme.neutralTextColor;
        return Kirigami.Theme.positiveTextColor;
    }

    function displayPercent(limit) {
        var rem = Plasmoid.configuration.showRemaining || root.globalShowRemaining;
        if (rem) {
            if (limit.remaining !== null && limit.remaining !== undefined)
                return Math.max(0, Math.min(100, limit.remaining));
            return 100 - limit.percent;
        }
        return Math.max(0, Math.min(100, limit.percent));
    }

    function panelLimit() {
        var pid = Plasmoid.configuration.providerId;
        var lid = Plasmoid.configuration.limitId;
        for (var i = 0; i < root.providers.length; ++i) {
            var p = root.providers[i];
            if (pid && p.id !== pid) continue;
            var ls = p.limits || [];
            for (var j = 0; j < ls.length; ++j) {
                if (ls[j].hidden || !ls[j].hasPercent) continue;
                if (lid && ls[j].id !== lid) continue;
                return { provider: p.name, limit: ls[j].name, percent: ls[j].percent, remaining: ls[j].remaining };
            }
        }
        return null;
    }

    function countdown(iso) {
        if (!iso) return "—";
        var target = Date.parse(iso);
        if (isNaN(target)) return "—";
        var s = Math.floor((target - Date.now()) / 1000);
        if (s <= 0) return t("now", "teraz");
        var d = Math.floor(s / 86400);
        var h = Math.floor((s % 86400) / 3600);
        var m = Math.floor((s % 3600) / 60);
        if (d > 0) return d + t("d ", "d ") + h + "h";
        if (h > 0) return h + "h " + m + "m";
        if (m > 0) return m + "m";
        return s + "s";
    }

    function formatTokens(n) {
        if (n === null || n === undefined) return "—";
        if (n >= 1e9) return (n / 1e9).toFixed(2) + "B";
        if (n >= 1e6) return (n / 1e6).toFixed(2) + "M";
        if (n >= 1e3) return (n / 1e3).toFixed(1) + "K";
        return String(n);
    }

    P5Support.DataSource {
        id: source
        engine: "executable"
        connectedSources: []
        onNewData: function (sourceName, data) {
            parseSnapshot(data["stdout"] || "");
            source.disconnectSource(sourceName);
        }
    }

    Timer {
        interval: 60000
        running: true
        repeat: true
        triggeredOnStart: true
        onTriggered: root.refreshData()
    }
    Timer {
        interval: 30000
        running: true
        repeat: true
        onTriggered: root.countdownTick += 1
    }

    compactRepresentation: MouseArea {
        id: compact
        Layout.minimumWidth: compactRow.implicitWidth + 8
        Layout.preferredWidth: compactRow.implicitWidth + 8
        Layout.preferredHeight: 32
        hoverEnabled: true
        onClicked: root.expanded = !root.expanded

        RowLayout {
            id: compactRow
            anchors.centerIn: parent
            spacing: 4
            Kirigami.Icon {
                source: "ai-usage-monitor-symbolic"
                Layout.preferredWidth: 22
                Layout.preferredHeight: 22
                opacity: compact.containsMouse ? 1.0 : 0.85
            }
            PlasmaComponents3.Label {
                visible: Plasmoid.configuration.showPercentInPanel && root.panelLimit() !== null
                text: {
                    root.countdownTick;
                    var l = root.panelLimit();
                    return l ? Math.round(l.percent) + "%" : "";
                }
                color: {
                    root.countdownTick;
                    var l = root.panelLimit();
                    return l ? root.colorFor(l.percent) : Kirigami.Theme.textColor;
                }
                font.bold: true
            }
        }
    }

    fullRepresentation: Item {
        id: full
        Layout.preferredWidth: 400
        Layout.preferredHeight: 560
        implicitWidth: 400
        implicitHeight: 560

        ColumnLayout {
            anchors.fill: parent
            spacing: 6

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 10
                Layout.rightMargin: 6
                Layout.topMargin: 6
                spacing: 6
                Kirigami.Icon {
                    source: "ai-usage-monitor-symbolic"
                    Layout.preferredWidth: 22
                    Layout.preferredHeight: 22
                }
                ColumnLayout {
                    spacing: 0
                    PlasmaComponents3.Label {
                        text: root.t("AI Usage Monitor", "Monitor AI Usage")
                        font.bold: true
                    }
                    PlasmaComponents3.Label {
                        text: root.snapshot && root.snapshot.lastSync
                              ? root.t("Last sync: ", "Ostatnia synchronizacja: ") + root.snapshot.lastSync.substring(11, 16) + " UTC"
                              : root.t("Waiting for data…", "Oczekiwanie na dane…")
                        opacity: 0.65
                        font.pointSize: 8
                    }
                }
                Item { Layout.fillWidth: true }
                PlasmaComponents3.ToolButton {
                    icon.name: "view-refresh"
                    text: root.t("Refresh", "Odśwież")
                    onClicked: {
                        source.disconnectSource("aium-ctl refresh");
                        source.connectSource("aium-ctl refresh");
                        root.refreshData();
                    }
                }
                PlasmaComponents3.ToolButton {
                    icon.name: "configure"
                    onClicked: {
                        if (Plasmoid.action && Plasmoid.action("configure"))
                            Plasmoid.action("configure").trigger();
                    }
                }
                PlasmaComponents3.ToolButton {
                    checkable: true
                    checked: Plasmoid.configuration.pinned
                    icon.name: "window-pin"
                    text: root.t("Pin", "Przypnij")
                    onToggled: Plasmoid.configuration.pinned = checked
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.12)
            }

            PlasmaComponents3.ScrollView {
                id: scrollArea
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                Layout.bottomMargin: 8
                contentWidth: availableWidth
                contentHeight: listCol.implicitHeight

                ColumnLayout {
                    id: listCol
                    width: scrollArea.availableWidth
                    spacing: 8

                    PlasmaComponents3.Label {
                        visible: root.providers.length === 0
                        text: root.t("No data yet. Make sure aium-daemon or aium-app is installed and running.",
                                     "Brak danych. Upewnij się, że aium-daemon lub aium-app jest zainstalowany i działa.")
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                        opacity: 0.65
                    }

                    Repeater {
                        model: root.providers
                        delegate: Rectangle {
                            id: card
                            Layout.fillWidth: true
                            implicitHeight: cardCol.implicitHeight + 14
                            radius: 6
                            color: Qt.rgba(Kirigami.Theme.backgroundColor.r, Kirigami.Theme.backgroundColor.g, Kirigami.Theme.backgroundColor.b, 0.55)
                            border.color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.14)
                            border.width: 1
                            property bool expanded: root.selectedId === modelData.id

                            ColumnLayout {
                                id: cardCol
                                anchors.fill: parent
                                anchors.margins: 7
                                spacing: 4

                                MouseArea {
                                    Layout.fillWidth: true
                                    implicitHeight: headerRow.implicitHeight
                                    onClicked: root.selectedId = (root.selectedId === modelData.id) ? "" : modelData.id

                                    RowLayout {
                                        id: headerRow
                                        anchors.fill: parent
                                        spacing: 7
                                        PlasmaComponents3.Label {
                                            text: modelData.name || modelData.id
                                            font.bold: true
                                            Layout.fillWidth: true
                                            elide: Text.ElideRight
                                        }
                                        PlasmaComponents3.Label {
                                            text: modelData.confidence || ""
                                            font.pointSize: 7
                                            opacity: 0.7
                                        }
                                        PlasmaComponents3.Label {
                                            text: card.expanded ? "▾" : "▸"
                                            opacity: 0.7
                                        }
                                    }
                                }

                                PlasmaComponents3.Label {
                                    visible: !!modelData.subscription && !!(modelData.subscription.name || modelData.subscription.renewsAt)
                                    text: {
                                        var s = modelData.subscription || {};
                                        var bits = [];
                                        if (s.name) bits.push(s.name);
                                        if (s.hasPrice) bits.push((s.currency === "USD" ? "$" : s.currency + " ") + Number(s.price).toFixed(2) + (s.billingPeriod === "yearly" ? root.t("/yr", "/rok") : root.t("/mo", "/mies.")));
                                        if (s.renewsAt) bits.push(root.t("renews ", "odnowienie ") + s.renewsAt.substring(0, 10));
                                        return bits.join(" · ");
                                    }
                                    opacity: 0.7
                                    font.pointSize: 8
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                }

                                Repeater {
                                    model: (modelData.limits || []).filter(function (l) { return !l.hidden && l.hasPercent; })
                                    delegate: ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        RowLayout {
                                            Layout.fillWidth: true
                                            PlasmaComponents3.Label {
                                                text: modelData.name
                                                font.pointSize: 9
                                                Layout.fillWidth: true
                                                elide: Text.ElideRight
                                            }
                                            PlasmaComponents3.Label {
                                                text: {
                                                    root.countdownTick;
                                                    return Math.round(modelData.percent) + "% " + root.t("used", "wykorzystano");
                                                }
                                                font.bold: true
                                                font.pointSize: 9
                                                color: root.colorFor(modelData.percent)
                                            }
                                        }
                                        Rectangle {
                                            Layout.fillWidth: true
                                            implicitHeight: 7
                                            radius: 3.5
                                            color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.14)
                                            Rectangle {
                                                width: parent.width * root.displayPercent(modelData) / 100
                                                height: parent.height
                                                radius: 3.5
                                                color: root.colorFor(modelData.percent)
                                                Behavior on width { NumberAnimation { duration: 180 } }
                                            }
                                        }
                                        RowLayout {
                                            Layout.fillWidth: true
                                            PlasmaComponents3.Label {
                                                text: {
                                                    root.countdownTick;
                                                    var bits = [];
                                                    if (modelData.hasRemaining)
                                                        bits.push(root.t("Remaining: ", "Pozostało: ") + Math.round(modelData.remaining) + "%");
                                                    if (modelData.resetsAt)
                                                        bits.push(root.t("resets in ", "reset za ") + root.countdown(modelData.resetsAt));
                                                    return bits.join(" · ");
                                                }
                                                font.pointSize: 8
                                                opacity: 0.65
                                                Layout.fillWidth: true
                                                elide: Text.ElideRight
                                            }
                                        }
                                    }
                                }

                                Repeater {
                                    model: (modelData.limits || []).filter(function (l) { return !l.hidden && !l.hasPercent && l.hasUsed; })
                                    delegate: RowLayout {
                                        Layout.fillWidth: true
                                        PlasmaComponents3.Label {
                                            text: modelData.name
                                            font.pointSize: 9
                                            Layout.fillWidth: true
                                            elide: Text.ElideRight
                                        }
                                        PlasmaComponents3.Label {
                                            text: Number(modelData.used).toFixed(1) + " " + (modelData.unit || "")
                                            font.bold: true
                                            font.pointSize: 9
                                        }
                                    }
                                }

                                PlasmaComponents3.Label {
                                    visible: (modelData.limits || []).filter(function (l) { return !l.hidden; }).length === 0 && modelData.hasTokens === true
                                    text: "In: " + root.formatTokens(modelData.inputTokens) + " · Out: " + root.formatTokens(modelData.outputTokens)
                                          + (modelData.models && modelData.models.length ? " · " + modelData.models.length + " " + root.t("models", "modeli") : "")
                                    font.pointSize: 9
                                    Layout.fillWidth: true
                                }
                                PlasmaComponents3.Label {
                                    visible: (modelData.limits || []).filter(function (l) { return !l.hidden; }).length === 0 && modelData.hasTokens !== true
                                    text: (modelData.unavailable && modelData.unavailable.length > 0)
                                          ? root.t("Unavailable", "Niedostępne") + ": " + String(modelData.unavailable[0]).split(": ").slice(1).join(": ")
                                          : root.t("No usage data", "Brak danych o wykorzystaniu")
                                    font.pointSize: 9
                                    opacity: 0.65
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }

                                PlasmaComponents3.Label {
                                    visible: !!modelData.error
                                    text: modelData.error || ""
                                    font.pointSize: 8
                                    color: Kirigami.Theme.neutralTextColor
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }

                                // Expanded details
                                ColumnLayout {
                                    visible: card.expanded
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Rectangle {
                                        Layout.fillWidth: true
                                        implicitHeight: 1
                                        color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.12)
                                    }
                                    PlasmaComponents3.Label {
                                        visible: modelData.hasBalance === true
                                        text: root.t("Balance: ", "Saldo: ") + (modelData.balanceCurrency === "USD" ? "$" : modelData.balanceCurrency + " ") + Number(modelData.balanceAmount || 0).toFixed(2)
                                        font.pointSize: 9
                                        Layout.fillWidth: true
                                    }
                                    PlasmaComponents3.Label {
                                        visible: modelData.hasCosts === true
                                        text: root.t("Costs today / week / month: ", "Koszty dziś / tydzień / miesiąc: ")
                                              + "$" + Number(modelData.costToday || 0).toFixed(2) + " / $"
                                              + Number(modelData.costWeek || 0).toFixed(2) + " / $"
                                              + Number(modelData.costMonth || 0).toFixed(2)
                                        font.pointSize: 9
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                    }
                                    PlasmaComponents3.Label {
                                        visible: modelData.hasTokens === true
                                        text: "Tokens in " + root.formatTokens(modelData.inputTokens) + " · out " + root.formatTokens(modelData.outputTokens)
                                              + (modelData.requests ? " · " + root.t("requests ", "zapytań ") + modelData.requests : "")
                                        font.pointSize: 9
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                    }
                                    Repeater {
                                        model: (modelData.models || []).slice(0, 10)
                                        delegate: RowLayout {
                                            Layout.fillWidth: true
                                            PlasmaComponents3.Label {
                                                text: modelData.model
                                                font.pointSize: 8
                                                Layout.fillWidth: true
                                                elide: Text.ElideRight
                                            }
                                            PlasmaComponents3.Label {
                                                text: root.formatTokens(modelData.inputTokens) + " in / " + root.formatTokens(modelData.outputTokens) + " out"
                                                font.pointSize: 8
                                                opacity: 0.7
                                            }
                                        }
                                    }
                                    Repeater {
                                        model: modelData.unavailable || []
                                        delegate: PlasmaComponents3.Label {
                                            text: "— " + modelData
                                            font.pointSize: 8
                                            opacity: 0.65
                                            wrapMode: Text.WordWrap
                                            Layout.fillWidth: true
                                        }
                                    }
                                    Repeater {
                                        model: modelData.details || []
                                        delegate: PlasmaComponents3.Label {
                                            text: "• " + modelData
                                            font.pointSize: 8
                                            opacity: 0.75
                                            wrapMode: Text.WordWrap
                                            Layout.fillWidth: true
                                        }
                                    }
                                    PlasmaComponents3.Label {
                                        text: root.t("Source: ", "Źródło: ") + (modelData.source || "—") + " · " + (modelData.confidence || "")
                                        font.pointSize: 8
                                        opacity: 0.6
                                        wrapMode: Text.WordWrap
                                        Layout.fillWidth: true
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
