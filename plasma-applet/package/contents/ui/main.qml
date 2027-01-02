import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.plasmoid
import org.kde.plasma.components as PlasmaComponents3
import org.kde.plasma.plasma5support as P5Support
import org.kde.kirigami as Kirigami
import "timeformat.js" as TimeFormat

PlasmoidItem {
    id: root

    property var snapshot: ({})
    property var providers: []
    property string selectedId: ""
    property int countdownTick: 0
    property bool globalShowRemaining: false
    property string snapshotCommand: "aium-ctl applet-json"
    property string refreshCommand: "aium-ctl refresh --no-direct"
    property bool requestPending: false
    property bool refreshQueued: false
    property int failedRequests: 0
    property int pollIntervalMs: 60000
    property int maxPollIntervalMs: 300000
    property string lastPayload: ""
    property string lastPayloadKey: ""

    preferredRepresentation: compactRepresentation
    Plasmoid.status: Plasmoid.configuration.pinned ? PlasmaCore.Types.ActiveStatus : PlasmaCore.Types.PassiveStatus
    toolTipMainText: root.t("AI Usage Monitor", "Monitor AI Usage")
    toolTipSubText: {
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

    function providerName(p) {
        if (!p) return "";
        return (p.name && String(p.name).length > 0) ? String(p.name) : String(p.id || "");
    }

    function hasData(p) {
        return !!p && ((p.limits || []).length > 0 || p.hasTokens === true || p.hasBalance === true || p.hasCosts === true);
    }

    function isOk(p) {
        if (!p) return false;
        return root.hasData(p) && p.connection !== "error" && p.connection !== "offline" && p.connection !== "not_configured"
            && p.authStatus !== "unauthorized" && p.authStatus !== "expired" && p.authStatus !== "missing_key";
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

    function isAuthIssue(p) {
        return !!p && (p.authStatus === "unauthorized" || p.authStatus === "expired" || p.authStatus === "missing_key");
    }

    function needsAction(p) {
        if (!p) return false;
        return root.isAuthIssue(p) || p.connection === "not_configured" || p.connection === "error";
    }

    function actionLabel(p) {
        if (root.isAuthIssue(p) && p.authStatus !== "missing_key")
            return root.t("Sign in again", "Zaloguj ponownie");
        return root.t("Configure", "Skonfiguruj");
    }

    function statusFor(p) {
        if (root.isOk(p)) return Kirigami.Theme.positiveTextColor;
        if (p && (p.connection === "error" || p.connection === "offline"
                  || p.authStatus === "unauthorized" || p.authStatus === "expired"
                  || p.authStatus === "missing_key"))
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

    function nextBackoffMs() {
        if (root.failedRequests <= 1) return 120000;
        return root.maxPollIntervalMs;
    }
    function schedulePoll(delayMs) {
        pollTimer.stop();
        pollTimer.interval = Math.max(500, delayMs);
        pollTimer.start();
    }
    function refreshData() {
        if (root.requestPending) {
            root.refreshQueued = true;
            return;
        }
        root.requestPending = true;
        source.disconnectSource(root.snapshotCommand);
        source.connectSource(root.snapshotCommand);
        requestWatchdog.restart();
    }
    function requestFailed() {
        if (!root.requestPending) return;
        root.requestPending = false;
        requestWatchdog.stop();
        source.disconnectSource(root.snapshotCommand);
        root.failedRequests += 1;
        root.schedulePoll(root.nextBackoffMs());
        if (root.refreshQueued) {
            root.refreshQueued = false;
            root.schedulePoll(1000);
        }
    }
    function manualRefresh() {
        root.runCommand(root.refreshCommand);
        root.schedulePoll(1500);
    }
    function runCommand(cmd) {
        source.disconnectSource(cmd);
        source.connectSource(cmd);
    }
    function shellQuote(value) {
        return "'" + String(value).replace(/'/g, "'\\''") + "'";
    }
    function openAppSettings(section, providerId) {
        var cmd = "aium-app --settings --settings-section " + String(section);
        if (providerId !== undefined && providerId !== null && String(providerId).length > 0)
            cmd += " --settings-provider " + root.shellQuote(String(providerId));
        root.runCommand(cmd);
    }
    function openProviderSettings(providerId) {
        root.openAppSettings(0, providerId);
    }
    function openWizard() { root.runCommand("aium-app --wizard"); }

    function parseSnapshot(text) {
        if (!text) return false;
        if (text === root.lastPayload) return true;
        try {
            var obj = JSON.parse(text);
            if (!obj || !obj.providers) return false;
            var settings = obj.settings || {};
            var key = JSON.stringify(obj.providers)
                    + "|" + String(obj.lastSync || "")
                    + "|" + String(settings.showRemaining)
                    + "|" + String(settings.warnThreshold)
                    + "|" + String(settings.highThreshold)
                    + "|" + String(settings.criticalThreshold);
            if (key !== root.lastPayloadKey) {
                root.lastPayloadKey = key;
                root.snapshot = obj;
                root.providers = obj.providers;
                root.globalShowRemaining = settings.showRemaining === true;
                var list = root.configuredProviders();
                if (root.selectedId !== "" && !list.some(function (p) { return p.id === root.selectedId; }))
                    root.selectedId = "";
            }
            root.lastPayload = text;
            return true;
        } catch (e) {
            // Keep the previous snapshot on parse errors.
            return false;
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

    function showRemainingEffective() {
        return Plasmoid.configuration.showRemaining || root.globalShowRemaining;
    }

    function usedPercent(limit) {
        if (!limit || limit.hasPercent !== true) return null;
        var p = Number(limit.percent);
        if (!isFinite(p)) return null;
        return Math.max(0, Math.min(100, p));
    }

    // limit.remaining is a raw amount (or percentage points for percent limits);
    // remaining percent is always derived from the used percent so non-100 maxima
    // and currency limits render correctly.
    function remainingPercent(limit) {
        var used = root.usedPercent(limit);
        return used === null ? 0 : Math.max(0, Math.min(100, 100 - used));
    }

    function displayPercent(limit) {
        var used = root.usedPercent(limit);
        if (used === null) return 0;
        if (root.showRemainingEffective()) return root.remainingPercent(limit);
        return used;
    }

    function displayPercentLabel(limit) {
        if (root.usedPercent(limit) === null) return "";
        return Math.round(root.displayPercent(limit)) + "% "
               + (root.showRemainingEffective() ? root.t("remaining", "pozostało") : root.t("used", "wykorzystano"));
    }

    function otherPercentLabel(limit) {
        var used = root.usedPercent(limit);
        if (used === null) return "";
        var pct = root.showRemainingEffective() ? Math.round(used) : Math.round(100 - used);
        return (root.showRemainingEffective() ? root.t("Used: ", "Wykorzystano: ") : root.t("Remaining: ", "Pozostało: ")) + pct + "%";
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
    function formatAmount(limit, value) {
        if (value === null || value === undefined) return "—";
        var unit = limit && limit.unit ? limit.unit : "";
        if (unit === "usd") return root.formatMoney(value, "USD");
        if (unit === "percent") return Math.round(Number(value)) + "%";
        if (unit === "tokens") return root.formatTokens(value);
        return String(Number(value).toFixed(2)) + (unit ? " " + unit : "");
    }

    function limitDetailText(l) {
        if (!l) return "";
        var bits = [];
        if (l.unit && l.unit !== "percent") {
            if (l.hasRemaining && l.remaining !== null && l.remaining !== undefined) {
                bits.push(root.t("Remaining: ", "Pozostało: ") + root.formatAmount(l, l.remaining)
                    + (l.hasMax && l.max !== null && l.max !== undefined ? " / " + root.formatAmount(l, l.max) : ""));
            } else if (l.hasUsed && l.used !== null && l.used !== undefined) {
                bits.push(root.t("Used: ", "Wykorzystano: ") + root.formatAmount(l, l.used)
                    + (l.hasMax && l.max !== null && l.max !== undefined ? " / " + root.formatAmount(l, l.max) : ""));
            }
        } else {
            var otherPct = root.otherPercentLabel(l);
            if (otherPct) bits.push(otherPct);
        }
        if (l.resetsAt) bits.push(root.t("resets in ", "reset za ") + root.countdown(l.resetsAt));
        return bits.join(" · ");
    }

    function nonPercentLimitText(l) {
        if (!l) return "—";
        var bits = [];
        if (l.hasUsed && l.used !== null && l.used !== undefined)
            bits.push(root.t("Used: ", "Wykorzystano: ") + root.formatAmount(l, l.used));
        if (l.hasRemaining && l.remaining !== null && l.remaining !== undefined)
            bits.push(root.t("Remaining: ", "Pozostało: ") + root.formatAmount(l, l.remaining));
        if (l.hasMax && l.max !== null && l.max !== undefined)
            bits.push(root.t("Limit: ", "Limit: ") + root.formatAmount(l, l.max));
        if (l.resetsAt) bits.push(root.t("resets in ", "reset za ") + root.countdown(l.resetsAt));
        return bits.length ? bits.join(" · ") : "—";
    }

    function subscriptionLine(p) {
        if (!p) return "";
        var s = p.subscription || {};
        var bits = [];
        if (s.name) {
            var subName = String(s.name).trim();
            var pname = root.providerName(p).trim();
            var pid = String(p.id || "").trim();
            if (subName.length > 0
                && subName.toLowerCase() !== pname.toLowerCase()
                && subName.toLowerCase() !== pid.toLowerCase())
                bits.push(subName);
        }
        if (s.hasPrice) {
            bits.push(root.formatMoney(s.price, s.currency)
                + (s.billingPeriod === "yearly" ? root.t("/yr", "/rok") : root.t("/mo", "/mies.")));
        }
        if (s.renewsAt) bits.push(root.t("renews ", "odnowienie ") + String(s.renewsAt).substring(0, 10));
        return bits.join(" · ");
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
        var pl = Qt.locale().name.toLowerCase().indexOf("pl") >= 0;
        if (d > 0) return d + (pl ? "d " : "d ") + h + (pl ? " godz." : "h");
        if (h > 0) return h + (pl ? " godz. " : "h ") + m + (pl ? " min" : "m");
        if (m > 0) return m + (pl ? " min" : "m");
        return s + (pl ? " s" : "s");
    }

    Component.onCompleted: root.refreshData()

    P5Support.DataSource {
        id: source
        engine: "executable"
        connectedSources: []
        onNewData: function (sourceName, data) {
            if (sourceName === root.snapshotCommand) {
                requestWatchdog.stop();
                root.requestPending = false;
                var ok = root.parseSnapshot(data["stdout"] || "");
                source.disconnectSource(sourceName);
                if (ok) {
                    root.failedRequests = 0;
                    root.schedulePoll(root.pollIntervalMs);
                } else {
                    root.failedRequests += 1;
                    root.schedulePoll(root.nextBackoffMs());
                }
                if (root.refreshQueued) {
                    root.refreshQueued = false;
                    root.schedulePoll(600);
                }
                return;
            }
            source.disconnectSource(sourceName);
        }
    }

    Timer {
        id: pollTimer
        interval: root.pollIntervalMs
        repeat: false
        running: false
        onTriggered: root.refreshData()
    }
    Timer {
        id: requestWatchdog
        interval: 12000
        repeat: false
        running: false
        onTriggered: root.requestFailed()
    }
    Timer {
        id: countdownTimer
        interval: 30000
        running: root.expanded
        repeat: true
        onTriggered: root.countdownTick += 1
    }
    onExpandedChanged: {
        if (expanded) root.countdownTick += 1;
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
                    var l = root.panelLimit();
                    return l ? Math.round(l.percent) + "%" : "";
                }
                color: {
                    var l = root.panelLimit();
                    return l ? root.colorFor(l.percent) : Kirigami.Theme.textColor;
                }
                font.bold: true
            }
        }
    }

    fullRepresentation: Item {
        id: fullRep
        // Content-driven popup: compact when empty/small, never taller than the
        // available work area (screen geometry minus panels/taskbars).
        readonly property real availScreenW: {
            var r = Plasmoid.availableScreenRect;
            if (r && r.width > 0) return r.width;
            var g = Plasmoid.screenGeometry;
            return (g && g.width > 0) ? g.width : 0;
        }
        readonly property real availScreenH: {
            var r = Plasmoid.availableScreenRect;
            if (r && r.height > 0) return r.height;
            var g = Plasmoid.screenGeometry;
            return (g && g.height > 0) ? g.height : 0;
        }
        readonly property real maxPopupHeight: availScreenH > 0
            ? Math.max(160, Math.floor(availScreenH - 24))
            : 360
        readonly property real maxListHeight: Math.max(72, Math.min(416,
            maxPopupHeight - headerRow.implicitHeight - bottomAdd.implicitHeight - 46))

        implicitWidth: 380
        implicitHeight: mainCol.implicitHeight
        Layout.minimumWidth: 250
        Layout.preferredWidth: availScreenW > 0
            ? Math.min(400, Math.max(280, Math.floor(availScreenW - 24)))
            : 380
        Layout.maximumWidth: Layout.preferredWidth
        Layout.minimumHeight: Math.min(implicitHeight, 120)
        Layout.preferredHeight: implicitHeight
        Layout.maximumHeight: maxPopupHeight

        ColumnLayout {
            id: mainCol
            width: parent.width
            spacing: 0

            // Header: title column can shrink, icon-only buttons with tooltips never clip.
            RowLayout {
                id: headerRow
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
                    Layout.minimumWidth: 0
                    spacing: 0
                    PlasmaComponents3.Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: root.t("AI Usage Monitor", "Monitor AI Usage")
                        font.bold: true
                        elide: Text.ElideRight
                    }
                    PlasmaComponents3.Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: root.snapshot && root.snapshot.lastSync
                              ? root.t("Last sync: ", "Ostatnia synchronizacja: ") + TimeFormat.formatLocalTime(root.snapshot.lastSync)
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
                    Layout.preferredWidth: 28
                    Layout.preferredHeight: 28
                    PlasmaComponents3.ToolTip { text: parent.text }
                    onClicked: root.manualRefresh()
                }
                PlasmaComponents3.ToolButton {
                    icon.name: "configure"
                    text: root.t("Settings", "Ustawienia")
                    display: PlasmaComponents3.AbstractButton.IconOnly
                    Layout.preferredWidth: 28
                    Layout.preferredHeight: 28
                    PlasmaComponents3.ToolTip { text: parent.text }
                    onClicked: root.openAppSettings(0, "")
                }
                PlasmaComponents3.ToolButton {
                    checkable: true
                    checked: Plasmoid.configuration.pinned
                    icon.name: "window-pin"
                    text: root.t("Pin panel", "Przypnij panel")
                    display: PlasmaComponents3.AbstractButton.IconOnly
                    Layout.preferredWidth: 28
                    Layout.preferredHeight: 28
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
                Layout.preferredHeight: Math.min(fullRep.maxListHeight, Math.max(44, listCol.implicitHeight))
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                Layout.topMargin: 8
                Layout.bottomMargin: 4
                clip: true
                contentWidth: availableWidth
                contentHeight: listCol.implicitHeight
                QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff
                QQC2.ScrollBar.vertical.policy: QQC2.ScrollBar.AsNeeded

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
                            Layout.minimumWidth: 0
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
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 7
                                spacing: 5

                                // Title + status + direct remediation action; whole row toggles expansion.
                                Item {
                                    Layout.fillWidth: true
                                    implicitHeight: headerCol.implicitHeight
                                    MouseArea {
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: root.selectedId = (root.selectedId === modelData.id) ? "" : modelData.id
                                    }
                                    ColumnLayout {
                                        id: headerCol
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        spacing: 2
                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 6
                                            PlasmaComponents3.Label {
                                                text: root.providerName(modelData)
                                                font.bold: true
                                                Layout.fillWidth: true
                                                Layout.minimumWidth: 0
                                                elide: Text.ElideRight
                                            }
                                            PlasmaComponents3.ToolButton {
                                                visible: root.needsAction(modelData)
                                                icon.name: "configure"
                                                text: root.actionLabel(modelData)
                                                display: PlasmaComponents3.AbstractButton.IconOnly
                                                Layout.preferredWidth: 28
                                                Layout.preferredHeight: 28
                                                PlasmaComponents3.ToolTip { text: parent.text }
                                                onClicked: root.openProviderSettings(modelData.id)
                                            }
                                            PlasmaComponents3.Label {
                                                text: card.expanded ? "▾" : "▸"
                                                opacity: 0.7
                                            }
                                        }
                                        PlasmaComponents3.Label {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            visible: !root.isOk(modelData)
                                            wrapMode: Text.WordWrap
                                            text: root.shortStatus(modelData)
                                            color: root.statusFor(modelData)
                                            font.pointSize: 8
                                            font.bold: true
                                        }
                                    }
                                }

                                PlasmaComponents3.Label {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    wrapMode: Text.WordWrap
                                    font.pointSize: 8
                                    opacity: 0.7
                                    visible: text.length > 0
                                    text: root.subscriptionLine(modelData)
                                }

                                PlasmaComponents3.Label {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    elide: Text.ElideRight
                                    font.pointSize: 9
                                    visible: modelData.hasBalance === true
                                    text: root.t("Balance: ", "Saldo: ") + root.formatMoney(modelData.balanceAmount, modelData.balanceCurrency)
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
                                                Layout.minimumWidth: 0
                                                elide: Text.ElideRight
                                            }
                                            PlasmaComponents3.Label {
                                                text: {
                                                    root.countdownTick;
                                                    return root.displayPercentLabel(modelData);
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
                                                width: parent.width * Math.max(0, Math.min(100, root.displayPercent(modelData))) / 100
                                                height: parent.height
                                                radius: 3.5
                                                color: root.colorFor(modelData.percent)
                                                Behavior on width { NumberAnimation { duration: 180 } }
                                            }
                                        }
                                        PlasmaComponents3.Label {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            wrapMode: Text.WordWrap
                                            font.pointSize: 8
                                            opacity: 0.65
                                            visible: text.length > 0
                                            text: {
                                                root.countdownTick;
                                                return root.limitDetailText(modelData);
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
                                            Layout.minimumWidth: 0
                                            elide: Text.ElideRight
                                        }
                                        PlasmaComponents3.Label {
                                            text: {
                                                root.countdownTick;
                                                return root.nonPercentLimitText(modelData);
                                            }
                                            font.bold: true
                                            font.pointSize: 9
                                            horizontalAlignment: Text.AlignRight
                                            wrapMode: Text.WordWrap
                                            Layout.maximumWidth: card.width * 0.6
                                        }
                                    }
                                }

                                PlasmaComponents3.Label {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    font.pointSize: 9
                                    visible: root.isOk(modelData) && modelData.hasTokens === true
                                             && !card.expanded
                                             && (modelData.limits || []).filter(function (l) { return !l.hidden; }).length === 0
                                    elide: Text.ElideRight
                                    text: root.t("In: ", "Wej.: ") + root.formatTokens(modelData.inputTokens)
                                          + " · " + root.t("Out: ", "Wyj.: ") + root.formatTokens(modelData.outputTokens)
                                          + (modelData.models && modelData.models.length ? " · " + modelData.models.length + " " + root.t("models", "modeli") : "")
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
                                        Layout.minimumWidth: 0
                                        wrapMode: Text.WordWrap
                                        font.pointSize: 9
                                        visible: modelData.hasCosts === true
                                        text: {
                                            var today = modelData.hasCostToday === false ? "—" : root.formatMoney(modelData.costToday, modelData.costCurrency);
                                            var week = modelData.hasCostWeek === false ? "—" : root.formatMoney(modelData.costWeek, modelData.costCurrency);
                                            if (modelData.hasCostToday === false && modelData.hasCostWeek === false)
                                                return root.t("Costs this month: ", "Koszty w tym miesiącu: ") + root.formatMoney(modelData.costMonth, modelData.costCurrency);
                                            return root.t("Costs today / week / month: ", "Koszty dziś / tydz. / mies.: ")
                                                  + today + " / " + week + " / "
                                                  + root.formatMoney(modelData.costMonth, modelData.costCurrency);
                                        }
                                    }
                                    PlasmaComponents3.Label {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        wrapMode: Text.WordWrap
                                        font.pointSize: 9
                                        visible: modelData.hasTokens === true
                                        text: root.t("Tokens in ", "Tokeny wej. ") + root.formatTokens(modelData.inputTokens)
                                              + root.t(" / out ", " / wyj. ") + root.formatTokens(modelData.outputTokens)
                                              + (modelData.requests ? " · " + root.t("requests ", "zapytań ") + modelData.requests : "")
                                    }
                                    PlasmaComponents3.Label {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        wrapMode: Text.WordWrap
                                        font.pointSize: 8
                                        opacity: 0.65
                                        visible: !!modelData.error && !root.isAuthIssue(modelData)
                                        text: modelData.error || ""
                                    }
                                    Repeater {
                                        model: (modelData.models || []).slice(0, 5)
                                        delegate: RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 4
                                            PlasmaComponents3.Label {
                                                text: modelData.model
                                                font.pointSize: 8
                                                Layout.fillWidth: true
                                                Layout.minimumWidth: 0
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
                                    Repeater {
                                        model: modelData.details || []
                                        delegate: PlasmaComponents3.Label {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            wrapMode: Text.WordWrap
                                            font.pointSize: 8
                                            opacity: 0.65
                                            text: modelData
                                        }
                                    }
                                    Repeater {
                                        model: modelData.unavailable || []
                                        delegate: PlasmaComponents3.Label {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            wrapMode: Text.WordWrap
                                            font.pointSize: 8
                                            opacity: 0.65
                                            text: root.t("Unavailable: ", "Niedostępne: ") + modelData
                                        }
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
                onClicked: root.openAppSettings(0, "")
            }
        }
    }
}
