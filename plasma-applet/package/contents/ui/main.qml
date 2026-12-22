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
    toolTipMainText: root.t("AI Usage Monitor", "Monitor AI Usage")
    toolTipSubText: {
        root.countdownTick;
        var l = root.panelLimit();
        if (!l) return root.t("No configured services", "Brak skonfigurowanych usług");
        return l.limitName + ": " + Math.round(l.percent) + "%";
    }

    function t(en, pl) { return Qt.locale().name.toLowerCase().indexOf("pl") >= 0 ? pl : en }

    function limitName(name) {
        if (Qt.locale().name.toLowerCase().indexOf("pl") < 0) return name;
        var map = {
            "5-hour limit": "Limit 5-godzinny",
            "Weekly limit": "Limit tygodniowy",
            "Monthly allowance": "Miesięczny limit",
            "Daily limit": "Limit dzienny",
            "Monthly limit": "Limit miesięczny",
            "API key spending limit": "Limit wydatków klucza API",
            "Monthly budget": "Miesięczny budżet",
            "AI credits this month": "Kredyty AI w tym miesiącu",
            "Premium requests this month": "Żądania premium w tym miesiącu",
            "Opus weekly limit": "Limit tygodniowy Opus",
            "Sonnet weekly limit": "Limit tygodniowy Sonnet",
            "Extra usage this month": "Dodatkowe użycie w tym miesiącu",
            "Gemini Models — Weekly limit": "Modele Gemini — limit tygodniowy",
            "Gemini Models — 5-hour limit": "Modele Gemini — limit 5-godzinny",
            "Claude and GPT models — Weekly limit": "Modele Claude i GPT — limit tygodniowy",
            "Claude and GPT models — 5-hour limit": "Modele Claude i GPT — limit 5-godzinny"
        };
        return map[name] || name;
    }

    function configuredProviders() {
        return (root.providers || []).filter(function (p) { return p && p.configured === true; });
    }

    function hasData(p) {
        return !!p && ((p.limits || []).length > 0 || p.hasTokens === true || p.hasBalance === true || p.hasCosts === true);
    }

    function isOk(p) {
        if (!p) return false;
        return root.hasData(p) && p.connection !== "error" && p.connection !== "offline" && p.connection !== "not_configured"
            && p.authStatus !== "unauthorized" && p.authStatus !== "expired";
    }

    function shortStatus(p) {
        if (!p) return root.t("Data unavailable", "Dane niedostępne");
        if (p.authStatus === "unauthorized") return root.t("Login or authorization required", "Wymagane logowanie lub autoryzacja");
        if (p.authStatus === "expired") return root.t("Authorization expired", "Autoryzacja wygasła");
        if (p.authStatus === "missing_key" || p.connection === "not_configured") return root.t("Configuration required", "Wymagana konfiguracja");
        if (p.connection === "error" || p.connection === "offline") return root.t("No connection", "Brak połączenia");
        if (!root.hasData(p)) return root.t("Data unavailable", "Dane niedostępne");
        return root.t("Connected", "Połączono");
    }

    function statusFor(p) {
        if (root.isOk(p)) return Kirigami.Theme.positiveTextColor;
        if (p && (p.connection === "error" || p.connection === "offline"
                  || p.authStatus === "unauthorized" || p.authStatus === "expired"))
            return Kirigami.Theme.negativeTextColor;
        return Kirigami.Theme.neutralTextColor;
    }

    function confidenceLabel(c) {
        if (c === "live") return root.t("LIVE", "NA ŻYWO");
        if (c === "local") return root.t("LOCAL", "LOKALNE");
        if (c === "manual") return root.t("MANUAL", "RĘCZNE");
        if (c === "estimate") return root.t("ESTIMATE", "SZACUNEK");
        return root.t("UNAVAILABLE", "NIEDOSTĘPNE");
    }

    function refreshData() {
        source.disconnectSource(lastCommand);
        source.connectSource(lastCommand);
    }
    function runCommand(cmd) {
        source.disconnectSource(cmd);
        source.connectSource(cmd);
    }
    function openWizard() { root.runCommand("aium-app --wizard"); }
    function openConfigure() {
        try {
            var act = Plasmoid.internalAction ? Plasmoid.internalAction("configure") : null;
            if (act) { act.trigger(); return; }
        } catch (e) {}
        try {
            if (Plasmoid.action && Plasmoid.action("configure"))
                Plasmoid.action("configure").trigger();
        } catch (e2) {}
    }

    function parseSnapshot(text) {
        try {
            var obj = JSON.parse(text);
            if (!obj || !obj.providers) return;
            root.snapshot = obj;
            root.providers = obj.providers;
            root.globalShowRemaining = obj.settings ? (obj.settings.showRemaining === true) : false;
            var list = root.configuredProviders();
            if (root.selectedId !== "" && !list.some(function (p) { return p.id === root.selectedId; }))
                root.selectedId = "";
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
        var list = root.configuredProviders();
        for (var i = 0; i < list.length; ++i) {
            var p = list[i];
            if (pid && p.id !== pid) continue;
            var ls = p.limits || [];
            for (var j = 0; j < ls.length; ++j) {
                if (ls[j].hidden || !ls[j].hasPercent) continue;
                if (lid && ls[j].id !== lid) continue;
                return { provider: p.name, limitName: root.limitName(ls[j].name), percent: ls[j].percent };
            }
        }
        return null;
    }

    function countdown(iso) {
        if (!iso) return "—";
        var target = Date.parse(iso);
        if (isNaN(target)) return "—";
        var s = Math.floor((target - Date.now()) / 1000);
        if (s <= 0) return root.t("now", "teraz");
        var d = Math.floor(s / 86400);
        var h = Math.floor((s % 86400) / 3600);
        var m = Math.floor((s % 3600) / 60);
        if (d > 0) return d + "d " + h + "h";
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
    function formatMoney(v, cur) {
        if (v === null || v === undefined) return "—";
        cur = (cur || "USD").toUpperCase();
        return cur === "USD" ? "$" + Number(v).toFixed(2) : Number(v).toFixed(2) + " " + cur;
    }

    P5Support.DataSource {
        id: source
        engine: "executable"
        connectedSources: []
        onNewData: function (sourceName, data) {
            if (sourceName === root.lastCommand)
                root.parseSnapshot(data["stdout"] || "");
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
        Layout.minimumWidth: compactRow.implicitWidth + 10
        Layout.preferredWidth: compactRow.implicitWidth + 10
        Layout.minimumHeight: 28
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
        Layout.minimumWidth: 340
        Layout.preferredWidth: 420
        Layout.minimumHeight: 420
        Layout.preferredHeight: 560
        implicitWidth: 420
        implicitHeight: 560

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Header: title column can shrink; icon-only buttons with tooltips never clip.
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 10
                Layout.rightMargin: 6
                Layout.topMargin: 6
                Layout.bottomMargin: 4
                spacing: 4
                Kirigami.Icon {
                    source: "ai-usage-monitor-symbolic"
                    Layout.preferredWidth: 22
                    Layout.preferredHeight: 22
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    PlasmaComponents3.Label {
                        Layout.fillWidth: true
                        text: root.t("AI Usage Monitor", "Monitor AI Usage")
                        font.bold: true
                        elide: Text.ElideRight
                    }
                    PlasmaComponents3.Label {
                        Layout.fillWidth: true
                        text: root.snapshot && root.snapshot.lastSync
                              ? root.t("Last sync: ", "Ostatnia synchronizacja: ") + root.snapshot.lastSync.substring(11, 16) + " UTC"
                              : root.t("Waiting for data…", "Oczekiwanie na dane…")
                        opacity: 0.65
                        font.pointSize: 8
                        elide: Text.ElideRight
                    }
                }
                PlasmaComponents3.ToolButton {
                    icon.name: "view-refresh"
                    text: root.t("Refresh", "Odśwież")
                    display: PlasmaComponents3.AbstractButton.IconOnly
                    PlasmaComponents3.ToolTip { text: parent.text }
                    onClicked: {
                        root.runCommand("aium-ctl refresh");
                        root.refreshData();
                    }
                }
                PlasmaComponents3.ToolButton {
                    icon.name: "configure"
                    text: root.t("Settings", "Ustawienia")
                    display: PlasmaComponents3.AbstractButton.IconOnly
                    PlasmaComponents3.ToolTip { text: parent.text }
                    onClicked: root.openConfigure()
                }
                PlasmaComponents3.ToolButton {
                    checkable: true
                    checked: Plasmoid.configuration.pinned
                    icon.name: "window-pin"
                    text: root.t("Pin panel", "Przypnij panel")
                    display: PlasmaComponents3.AbstractButton.IconOnly
                    PlasmaComponents3.ToolTip { text: parent.text }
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
                Layout.topMargin: 8
                Layout.bottomMargin: 4
                contentWidth: availableWidth
                contentHeight: listCol.implicitHeight

                ColumnLayout {
                    id: listCol
                    width: scrollArea.availableWidth
                    spacing: 8

                    ColumnLayout {
                        visible: root.configuredProviders().length === 0
                        Layout.fillWidth: true
                        spacing: 8
                        PlasmaComponents3.Label {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            horizontalAlignment: Text.AlignHCenter
                            text: root.t("No configured services. Open the setup wizard to connect one.",
                                         "Brak skonfigurowanych usług. Otwórz kreator, aby połączyć usługę.")
                            opacity: 0.75
                        }
                        PlasmaComponents3.Button {
                            Layout.alignment: Qt.AlignHCenter
                            text: root.t("Open setup wizard", "Otwórz kreator")
                            onClicked: root.openWizard()
                        }
                    }

                    Repeater {
                        model: root.configuredProviders()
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

                                Item {
                                    Layout.fillWidth: true
                                    implicitHeight: headerRow.implicitHeight
                                    MouseArea {
                                        anchors.fill: parent
                                        onClicked: root.selectedId = (root.selectedId === modelData.id) ? "" : modelData.id
                                    }
                                    RowLayout {
                                        id: headerRow
                                        anchors.fill: parent
                                        spacing: 6
                                        PlasmaComponents3.Label {
                                            text: modelData.name || modelData.id
                                            font.bold: true
                                            Layout.fillWidth: true
                                            elide: Text.ElideRight
                                        }
                                        PlasmaComponents3.Label {
                                            visible: !root.isOk(modelData)
                                            text: root.shortStatus(modelData)
                                            color: root.statusFor(modelData)
                                            font.pointSize: 8
                                            font.bold: true
                                        }
                                        PlasmaComponents3.Label {
                                            text: card.expanded ? "▾" : "▸"
                                            opacity: 0.7
                                        }
                                    }
                                }

                                PlasmaComponents3.Label {
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    font.pointSize: 8
                                    opacity: 0.7
                                    visible: text.length > 0
                                    text: {
                                        var s = modelData.subscription || {};
                                        var bits = [];
                                        if (s.name) bits.push(s.name);
                                        if (s.hasPrice) bits.push(root.formatMoney(s.price, s.currency)
                                            + (s.billingPeriod === "yearly" ? root.t("/yr", "/rok") : root.t("/mo", "/mies.")));
                                        if (s.renewsAt) bits.push(root.t("renews ", "odnowienie ") + String(s.renewsAt).substring(0, 10));
                                        return bits.join(" · ");
                                    }
                                }

                                Repeater {
                                    model: (modelData.limits || []).filter(function (l) { return !l.hidden && l.hasPercent; })
                                    delegate: ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 6
                                            PlasmaComponents3.Label {
                                                text: root.limitName(modelData.name)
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
                                        PlasmaComponents3.Label {
                                            Layout.fillWidth: true
                                            elide: Text.ElideRight
                                            font.pointSize: 8
                                            opacity: 0.65
                                            text: {
                                                root.countdownTick;
                                                var bits = [];
                                                if (modelData.hasRemaining)
                                                    bits.push(root.t("Remaining: ", "Pozostało: ") + Math.round(modelData.remaining) + "%");
                                                if (modelData.resetsAt)
                                                    bits.push(root.t("resets in ", "reset za ") + root.countdown(modelData.resetsAt));
                                                return bits.join(" · ");
                                            }
                                        }
                                    }
                                }

                                Repeater {
                                    model: (modelData.limits || []).filter(function (l) { return !l.hidden && !l.hasPercent && (l.hasUsed || l.hasRemaining); })
                                    delegate: RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        PlasmaComponents3.Label {
                                            text: root.limitName(modelData.name)
                                            font.pointSize: 9
                                            Layout.fillWidth: true
                                            elide: Text.ElideRight
                                        }
                                        PlasmaComponents3.Label {
                                            text: Number(modelData.used || 0).toFixed(1) + " " + (modelData.unit === "usd" ? "$" : (modelData.unit || ""))
                                            font.bold: true
                                            font.pointSize: 9
                                        }
                                    }
                                }

                                PlasmaComponents3.Label {
                                    Layout.fillWidth: true
                                    font.pointSize: 9
                                    visible: root.isOk(modelData) && modelData.hasTokens === true
                                             && (modelData.limits || []).filter(function (l) { return !l.hidden; }).length === 0
                                    elide: Text.ElideRight
                                    text: root.t("In: ", "Wej.: ") + root.formatTokens(modelData.inputTokens)
                                          + " · " + root.t("Out: ", "Wyj.: ") + root.formatTokens(modelData.outputTokens)
                                          + (modelData.models && modelData.models.length ? " · " + modelData.models.length + " " + root.t("models", "modeli") : "")
                                }

                                PlasmaComponents3.Label {
                                    Layout.fillWidth: true
                                    font.pointSize: 9
                                    opacity: 0.85
                                    wrapMode: Text.WordWrap
                                    visible: !root.isOk(modelData)
                                    text: root.shortStatus(modelData)
                                    color: root.statusFor(modelData)
                                }

                                // Expanded details
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    visible: card.expanded
                                    spacing: 3
                                    Rectangle {
                                        Layout.fillWidth: true
                                        implicitHeight: 1
                                        color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.12)
                                    }
                                    PlasmaComponents3.Label {
                                        Layout.fillWidth: true
                                        font.pointSize: 9
                                        visible: modelData.hasBalance === true
                                        text: root.t("Balance: ", "Saldo: ") + root.formatMoney(modelData.balanceAmount, modelData.balanceCurrency)
                                    }
                                    PlasmaComponents3.Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                        font.pointSize: 9
                                        visible: modelData.hasCosts === true
                                        text: root.t("Costs today / week / month: ", "Koszty dziś / tydz. / mies.: ")
                                              + root.formatMoney(modelData.costToday, modelData.costCurrency) + " / "
                                              + root.formatMoney(modelData.costWeek, modelData.costCurrency) + " / "
                                              + root.formatMoney(modelData.costMonth, modelData.costCurrency)
                                    }
                                    PlasmaComponents3.Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                        font.pointSize: 9
                                        visible: modelData.hasTokens === true
                                        text: root.t("Tokens in ", "Tokeny wej. ") + root.formatTokens(modelData.inputTokens)
                                              + root.t(" / out ", " / wyj. ") + root.formatTokens(modelData.outputTokens)
                                              + (modelData.requests ? " · " + root.t("requests ", "zapytań ") + modelData.requests : "")
                                    }
                                    Repeater {
                                        model: (modelData.models || []).slice(0, 8)
                                        delegate: RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 4
                                            PlasmaComponents3.Label {
                                                text: modelData.model
                                                font.pointSize: 8
                                                Layout.fillWidth: true
                                                elide: Text.ElideRight
                                            }
                                            PlasmaComponents3.Label {
                                                text: root.formatTokens(modelData.inputTokens) + root.t(" in / ", " wej. / ")
                                                      + root.formatTokens(modelData.outputTokens) + root.t(" out", " wyj.")
                                                font.pointSize: 8
                                                opacity: 0.7
                                            }
                                        }
                                    }
                                    PlasmaComponents3.Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                        font.pointSize: 8
                                        opacity: 0.6
                                        text: root.t("Data source: ", "Źródło danych: ") + (modelData.source || "—")
                                              + " · " + root.confidenceLabel(modelData.confidence)
                                    }
                                    PlasmaComponents3.Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                        font.pointSize: 8
                                        opacity: 0.6
                                        text: root.t("Technical details and diagnostics are in AI Usage Monitor settings.",
                                                     "Szczegóły techniczne i diagnostyka są w ustawieniach AI Usage Monitor.")
                                    }
                                }
                            }
                        }
                    }
                }
            }

            PlasmaComponents3.Button {
                id: bottomAdd
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                Layout.bottomMargin: 8
                text: "+ " + root.t("Add provider", "Dodaj dostawcę")
                onClicked: root.openWizard()
            }
        }
    }
}
