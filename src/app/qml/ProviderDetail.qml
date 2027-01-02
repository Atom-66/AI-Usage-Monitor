import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "helpers.js" as H

Rectangle {
    id: root
    property var scrollItem: providerDetailScroll.contentItem
    color: theme.bg
    property var theme
    property var strings
    property var provider: ({})
    property var settings: ({})
    property bool showRemaining: false
    property int countdownTick: 0
    property bool loginBusy: false
    property string loginProviderId: ""
    property string loginMessage: ""
    property bool statsOpen: false
    property bool statsTouched: false
    signal toggleRemaining()
    signal back()
    signal hideLimit(string limitId, bool hide)
    signal editSubscription(string providerId)
    signal loginRequested(string providerId, string providerType)
    signal configureRequested(string providerId)
    signal cancelLoginRequested()

    readonly property string statusKey: H.shortStatusKey(provider)
    readonly property bool problematic: statusKey !== "statusOk"
    readonly property bool hasQuota: H.visiblePercentLimits(provider).length > 0
                                   || H.usageOnlyLimits(provider).length > 0
    readonly property bool hasLocalStats: provider.hasTokens === true
                                          || (provider.models || []).length > 0
                                          || dailyTotals().length > 0

    function dailyTotals() {
        var map = ({});
        var arr = root.provider.daily || [];
        for (var i = 0; i < arr.length; ++i) {
            var d = arr[i];
            if (!d.date) continue;
            if (!map[d.date]) map[d.date] = { date: d.date, tokens: 0, cost: 0 };
            map[d.date].tokens += (d.inputTokens || 0) + (d.outputTokens || 0);
            map[d.date].cost += (d.cost || 0);
        }
        var out = [];
        for (var k in map) out.push(map[k]);
        out.sort(function (a, b) { return a.date < b.date ? -1 : 1; });
        if (out.length > 14) out = out.slice(out.length - 14);
        return out;
    }
    function loginBusyForMe() {
        return root.loginBusy && (root.loginProviderId === "" || root.loginProviderId === root.provider.id);
    }
    function canBrowserLogin() {
        return root.provider.type === "opencode-go" || root.provider.type === "codex";
    }
    function subscriptionTitle() {
        var s = root.provider.subscription || {};
        if (!s.name) return H.t(root.strings, "unavailable");
        var st = (s.status && s.status !== "unknown") ? s.status : "";
        if (st === "" || st === "active")
            return H.t(root.strings, "subscriptionActive") + ": " + s.name;
        return s.name + " (" + st + ")";
    }
    onProviderChanged: {
        root.statsOpen = !root.hasQuota;
        root.statsTouched = false;
    }
    Component.onCompleted: root.statsOpen = !root.hasQuota

    component BannerButton: Button {
        id: bb
        property bool primary: false
        implicitHeight: 28
        font.pixelSize: 10
        background: Rectangle {
            radius: 5
            color: bb.primary
                   ? (bb.hovered ? Qt.darker(root.theme.accent, 1.1) : root.theme.accent)
                   : (bb.hovered ? root.theme.cardAlt : root.theme.card)
            border.color: bb.primary ? root.theme.accent : root.theme.border
            border.width: 1
            opacity: bb.enabled ? 1.0 : 0.55
        }
        contentItem: Label {
            text: bb.text
            color: bb.primary ? "#ffffff" : root.theme.text
            font.pixelSize: 10
            font.bold: bb.primary
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            color: theme.card
            border.color: theme.border
            border.width: 1
            implicitHeight: topBar.implicitHeight + 12
            RowLayout {
                id: topBar
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                anchors.topMargin: 6
                spacing: 6
                Button {
                    text: "‹ " + H.t(root.strings, "back")
                    flat: true
                    font.pixelSize: 11
                    implicitHeight: 30
                    onClicked: root.back()
                }
                Item { Layout.fillWidth: true }
                Button {
                    visible: root.provider.type !== undefined && root.provider.type !== ""
                    text: H.t(root.strings, "editSubscription")
                    flat: true
                    font.pixelSize: 10
                    implicitHeight: 30
                    onClicked: root.editSubscription(root.provider.id)
                }
            }
        }

        ScrollView {
            id: providerDetailScroll
                    focus: visible
            activeFocusOnTab: true
            Keys.onPressed: function(event) {
                if (H.handleScrollKeys(event, providerDetailScroll.contentItem)) event.accepted = true
            }
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            contentHeight: detailContent.height
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ScrollBar.vertical.policy: contentHeight > height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded

            Item {
                id: detailContent
                width: providerDetailScroll.availableWidth
                height: innerPaddedCol.implicitHeight + 24
                ColumnLayout {
                    id: innerPaddedCol
                    x: 12
                    y: 10
                    width: parent.width - 24
                    spacing: 10

                    // Header
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Rectangle {
                            width: 40; height: 40; radius: 10
                            color: H.providerColor(root.provider.type, root.theme)
                            Label {
                                anchors.centerIn: parent
                                text: H.providerInitial(root.provider)
                                color: "#ffffff"; font.bold: true; font.pixelSize: 18
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 1
                            Label {
                                Layout.fillWidth: true
                                text: root.provider.name || ""
                                color: root.theme.text; font.bold: true; font.pixelSize: 16
                                elide: Text.ElideRight
                            }
                            Label {
                                Layout.fillWidth: true
                                text: [root.provider.account, root.provider.plan].filter(function (x) { return !!x && x !== root.provider.name; }).join(" • ")
                                visible: text.length > 0
                                color: root.theme.muted; font.pixelSize: 11
                                elide: Text.ElideRight
                            }
                        }
                        Rectangle {
                            radius: 5; color: root.theme.cardAlt
                            border.color: H.badgeColor(root.provider.confidence, root.theme)
                            implicitWidth: detBadge.implicitWidth + 10; implicitHeight: detBadge.implicitHeight + 4
                            Label {
                                id: detBadge
                                anchors.centerIn: parent
                                text: H.badgeLabel(root.provider.confidence, root.provider.subscription ? root.provider.subscription.source : "", root.strings)
                                font.pixelSize: 9; font.bold: true
                                color: H.badgeColor(root.provider.confidence, root.theme)
                            }
                        }
                    }

                    // Status and direct remediation action; raw technical errors stay in Settings -> Diagnostics.
                    Rectangle {
                        visible: root.statusKey !== "statusOk"
                        Layout.fillWidth: true
                        color: root.theme.card; radius: 8
                        border.color: H.statusColor(root.provider, root.theme)
                        implicitHeight: statusCol.implicitHeight + 16
                        ColumnLayout {
                            id: statusCol
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 6
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                Rectangle { width: 8; height: 8; radius: 4; color: H.statusColor(root.provider, root.theme) }
                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                                    text: H.shortStatusText(root.provider, root.strings)
                                    color: H.statusColor(root.provider, root.theme)
                                    font.pixelSize: 11; font.bold: true
                                }
                            }
                            Label {
                                Layout.fillWidth: true; wrapMode: Text.WordWrap
                                visible: root.loginBusyForMe() && root.loginMessage.length > 0
                                text: root.loginMessage
                                color: root.theme.muted; font.pixelSize: 10
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: 6
                                BannerButton {
                                    visible: root.canBrowserLogin()
                                    primary: true
                                    text: root.loginBusyForMe() ? H.t(root.strings, "browserLoginWaiting")
                                                                : H.t(root.strings, "browserLoginAgain")
                                    enabled: !root.loginBusyForMe()
                                    onClicked: root.loginRequested(root.provider.id, root.provider.type)
                                }
                                BannerButton {
                                    visible: root.loginBusyForMe()
                                    text: H.t(root.strings, "browserLoginCancel")
                                    onClicked: root.cancelLoginRequested()
                                }
                                BannerButton {
                                    text: H.t(root.strings, "configureAction")
                                    onClicked: root.configureRequested(root.provider.id)
                                }
                            }
                        }
                    }

                    // Active subscription block (name, price, renewal, expiry)
                    Rectangle {
                        visible: root.provider.type !== undefined && root.provider.type !== ""
                        Layout.fillWidth: true
                        color: root.theme.card
                        radius: 8
                        border.color: root.theme.border
                        implicitHeight: subCol.implicitHeight + 16
                        ColumnLayout {
                            id: subCol
                            anchors.fill: parent
                            anchors.margins: 8
                            spacing: 3
                            Label { text: H.t(root.strings, "subscription"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: root.subscriptionTitle()
                                color: root.theme.text; font.pixelSize: 12; font.bold: true
                            }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                visible: !!(root.provider.subscription && root.provider.subscription.hasPrice)
                                text: H.formatMoney(root.provider.subscription ? root.provider.subscription.price : null,
                                                    root.provider.subscription ? root.provider.subscription.currency : "USD")
                                      + ((root.provider.subscription && root.provider.subscription.billingPeriod === "yearly")
                                         ? " " + H.t(root.strings, "perYear") : " " + H.t(root.strings, "perMonth"))
                                color: root.theme.text; font.pixelSize: 12
                            }
                            Label {
                                objectName: "subscriptionRenewsLabel"
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                visible: !!(root.provider.subscription && root.provider.subscription.renewsAt)
                                text: H.t(root.strings, "renews") + ": " + H.formatDate(root.provider.subscription ? root.provider.subscription.renewsAt : "")
                                      + " (" + H.t(root.strings, "in") + " " + H.countdown(root.provider.subscription ? root.provider.subscription.renewsAt : "", root.strings, root.countdownTick) + ")"
                                color: root.theme.muted; font.pixelSize: 11
                            }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                visible: !!(root.provider.subscription && root.provider.subscription.expiresAt)
                                text: H.t(root.strings, "expires") + ": " + H.formatDate(root.provider.subscription ? root.provider.subscription.expiresAt : "")
                                color: root.theme.muted; font.pixelSize: 11
                            }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                visible: !!(root.provider.subscription && root.provider.subscription.note)
                                text: root.provider.subscription ? (root.provider.subscription.note || "") : ""
                                color: root.theme.muted; font.pixelSize: 10
                            }
                        }
                    }

                    // Limits
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Label {
                            text: H.t(root.strings, "limits"); color: root.theme.text; font.bold: true; font.pixelSize: 13
                            Layout.fillWidth: true
                        }
                        Button {
                            flat: true; font.pixelSize: 10; implicitHeight: 26
                            text: root.showRemaining ? H.t(root.strings, "showUsed") : H.t(root.strings, "showRemaining")
                            onClicked: root.toggleRemaining()
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        visible: !root.hasQuota
                        text: H.t(root.strings, "noLimitData")
                        color: root.theme.muted; font.pixelSize: 11
                    }
                    Repeater {
                        model: H.visiblePercentLimits(root.provider)
                        delegate: Rectangle {
                            Layout.fillWidth: true
                            property var limit: modelData
                            property color barColor: H.colorFor(modelData.percent,
                                                                root.settings.warnThreshold || 60,
                                                                root.settings.highThreshold || 80,
                                                                root.settings.criticalThreshold || 95,
                                                                root.theme)
                            color: root.theme.card
                            radius: 8
                            border.color: root.theme.border
                            opacity: modelData.hidden ? 0.55 : 1.0
                            implicitHeight: limitCol.implicitHeight + 16
                            ColumnLayout {
                                id: limitCol
                                anchors.fill: parent
                                anchors.margins: 8
                                spacing: 4
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    Label {
                                        text: H.limitName(modelData.name, root.strings)
                                        color: root.theme.text; font.pixelSize: 12; font.bold: true
                                        Layout.fillWidth: true; elide: Text.ElideRight
                                    }
                                    Label {
                                        visible: modelData.hasPercent
                                        text: {
                                            var shown = H.displayPercent(modelData, root.showRemaining);
                                            return H.formatNumber(shown, 1) + "% "
                                                + (root.showRemaining ? H.t(root.strings, "remainingWord") : H.t(root.strings, "usedWord"));
                                        }
                                        color: parent.parent.parent.barColor; font.pixelSize: 10; font.bold: true
                                    }
                                    Button {
                                        flat: true; font.pixelSize: 9; implicitHeight: 22
                                        text: modelData.hidden ? H.t(root.strings, "show") : H.t(root.strings, "hide")
                                        onClicked: root.hideLimit(modelData.id, !modelData.hidden)
                                    }
                                }
                                Rectangle {
                                    visible: modelData.hasPercent
                                    Layout.fillWidth: true
                                    implicitHeight: 10; radius: 5; color: root.theme.track
                                    Rectangle {
                                        width: parent.width * H.clamp(H.displayPercent(modelData, root.showRemaining), 0, 100) / 100
                                        height: parent.height; radius: 5
                                        color: parent.parent.parent.barColor
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    font.pixelSize: 10; color: root.theme.muted
                                    text: {
                                        var bits = [];
                                        if (modelData.unit === "percent") {
                                            if (root.showRemaining && modelData.hasUsed)
                                                bits.push(H.t(root.strings, "usedLabel") + ": " + H.formatNumber(modelData.percent, 1) + "%");
                                            else if (!root.showRemaining && modelData.hasRemaining)
                                                bits.push(H.t(root.strings, "remainingLabel") + ": " + H.formatNumber(modelData.remaining, 1) + "%");
                                        } else {
                                            if (modelData.hasRemaining)
                                                bits.push(H.t(root.strings, "remainingLabel") + ": " + H.formatAmount(modelData, modelData.remaining));
                                            if (modelData.hasUsed)
                                                bits.push(H.t(root.strings, "usedLabel") + ": " + H.formatAmount(modelData, modelData.used)
                                                          + (modelData.hasMax ? " / " + H.formatAmount(modelData, modelData.max) : ""));
                                        }
                                        if (modelData.resetsAt)
                                            bits.push(H.t(root.strings, "resetsIn") + " " + H.countdown(modelData.resetsAt, root.strings, root.countdownTick)
                                                      + " (" + H.formatDateTime(modelData.resetsAt) + ")");
                                        return bits.join(" • ");
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    font.pixelSize: 10; color: root.theme.muted
                                    visible: text.length > 0
                                    text: modelData.note || ""
                                }
                            }
                        }
                    }
                    Repeater {
                        model: H.usageOnlyLimits(root.provider)
                        delegate: Rectangle {
                            Layout.fillWidth: true
                            color: root.theme.card; radius: 8; border.color: root.theme.border
                            implicitHeight: usageCol.implicitHeight + 14
                            ColumnLayout {
                                id: usageCol
                                anchors.fill: parent
                                anchors.margins: 7
                                spacing: 2
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    Label {
                                        Layout.fillWidth: true
                                        text: H.limitName(modelData.name, root.strings)
                                        color: root.theme.text; font.pixelSize: 11; elide: Text.ElideRight
                                    }
                                    Label {
                                        text: (modelData.hasUsed ? H.t(root.strings, "usedLabel") : H.t(root.strings, "remainingLabel"))
                                              + ": " + H.formatAmount(modelData, modelData.hasUsed ? modelData.used : modelData.remaining)
                                        color: root.theme.text; font.pixelSize: 11; font.bold: true
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                                    visible: !!modelData.resetsAt
                                    font.pixelSize: 10; color: root.theme.muted
                                    text: H.t(root.strings, "resetsIn") + " " + H.countdown(modelData.resetsAt, root.strings, root.countdownTick)
                                          + " (" + H.formatDateTime(modelData.resetsAt) + ")"
                                }
                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                                    visible: text.length > 0
                                    font.pixelSize: 10; color: root.theme.muted
                                    text: modelData.note || ""
                                }
                            }
                        }
                    }

                    // Balance / credits
                    Rectangle {
                        visible: root.provider.hasBalance === true
                        Layout.fillWidth: true
                        color: root.theme.card; radius: 8; border.color: root.theme.border
                        implicitHeight: balCol.implicitHeight + 16
                        ColumnLayout {
                            id: balCol
                            anchors.fill: parent; anchors.margins: 8; spacing: 2
                            Label { text: H.t(root.strings, "balance"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                            Label {
                                Layout.fillWidth: true; wrapMode: Text.WordWrap
                                text: H.formatMoney(root.provider.balanceAmount, root.provider.balanceCurrency)
                                color: root.theme.text; font.pixelSize: 18; font.bold: true
                            }
                        }
                    }

                    // Costs
                    Rectangle {
                        visible: root.provider.hasCosts === true
                        Layout.fillWidth: true
                        color: root.theme.card; radius: 8; border.color: root.theme.border
                        implicitHeight: costCol.implicitHeight + 16
                        ColumnLayout {
                            id: costCol
                            anchors.fill: parent; anchors.margins: 8; spacing: 3
                            Label { text: H.t(root.strings, "costs"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                            GridLayout {
                                Layout.fillWidth: true
                                columns: 3; columnSpacing: 10; rowSpacing: 2
                                Label { text: H.t(root.strings, "today"); color: root.theme.muted; font.pixelSize: 10; Layout.fillWidth: true }
                                Label { text: H.t(root.strings, "thisWeek"); color: root.theme.muted; font.pixelSize: 10; Layout.fillWidth: true }
                                Label { text: H.t(root.strings, "thisMonth"); color: root.theme.muted; font.pixelSize: 10; Layout.fillWidth: true }
                                Label { text: H.formatCost(root.provider.costToday, root.provider.costCurrency, root.provider.hasCostToday); color: root.theme.text; font.pixelSize: 12; font.bold: true; Layout.fillWidth: true; elide: Text.ElideRight }
                                Label { text: H.formatCost(root.provider.costWeek, root.provider.costCurrency, root.provider.hasCostWeek); color: root.theme.text; font.pixelSize: 12; font.bold: true; Layout.fillWidth: true; elide: Text.ElideRight }
                                Label { text: H.formatMoney(root.provider.costMonth, root.provider.costCurrency); color: root.theme.text; font.pixelSize: 12; font.bold: true; Layout.fillWidth: true; elide: Text.ElideRight }
                            }
                        }
                    }

                    // Local CLI statistics: clearly separated from current subscription limits.
                    Rectangle {
                        visible: root.hasLocalStats
                        Layout.fillWidth: true
                        color: root.theme.card; radius: 8; border.color: root.theme.border
                        implicitHeight: localCol.implicitHeight + 16
                        ColumnLayout {
                            id: localCol
                            anchors.fill: parent; anchors.margins: 8; spacing: 6
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                Label {
                                    Layout.fillWidth: true
                                    text: H.t(root.strings, "localStatistics")
                                    color: root.theme.muted; font.pixelSize: 10; font.bold: true
                                    elide: Text.ElideRight
                                }
                                Button {
                                    flat: true; font.pixelSize: 9; implicitHeight: 24
                                    text: root.statsOpen ? H.t(root.strings, "hide") : H.t(root.strings, "show")
                                    onClicked: {
                                        root.statsTouched = true;
                                        root.statsOpen = !root.statsOpen;
                                    }
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                visible: root.statsOpen
                                text: H.t(root.strings, "localStatsNotice")
                                color: root.theme.muted; font.pixelSize: 9
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                visible: root.statsOpen
                                spacing: 8

                                Rectangle {
                                    visible: root.provider.hasTokens === true
                                    Layout.fillWidth: true
                                    color: root.theme.cardAlt; radius: 6
                                    implicitHeight: tokCol.implicitHeight + 12
                                    ColumnLayout {
                                        id: tokCol
                                        anchors.fill: parent; anchors.margins: 6; spacing: 2
                                        Label { text: H.t(root.strings, "tokens"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                                        GridLayout {
                                            Layout.fillWidth: true
                                            columns: 2; columnSpacing: 12; rowSpacing: 2
                                            Label { Layout.fillWidth: true; text: H.t(root.strings, "inputTokens"); color: root.theme.muted; font.pixelSize: 11 }
                                            Label { text: H.formatTokens(root.provider.inputTokens); color: root.theme.text; font.pixelSize: 11; font.bold: true; horizontalAlignment: Text.AlignRight }
                                            Label { Layout.fillWidth: true; text: H.t(root.strings, "outputTokens"); color: root.theme.muted; font.pixelSize: 11 }
                                            Label { text: H.formatTokens(root.provider.outputTokens); color: root.theme.text; font.pixelSize: 11; font.bold: true; horizontalAlignment: Text.AlignRight }
                                            Label { Layout.fillWidth: true; text: H.t(root.strings, "cacheRead"); color: root.theme.muted; font.pixelSize: 11 }
                                            Label { text: H.formatTokens(root.provider.cacheReadTokens); color: root.theme.text; font.pixelSize: 11; horizontalAlignment: Text.AlignRight }
                                            Label { Layout.fillWidth: true; text: H.t(root.strings, "cacheWrite"); color: root.theme.muted; font.pixelSize: 11 }
                                            Label { text: H.formatTokens(root.provider.cacheCreationTokens); color: root.theme.text; font.pixelSize: 11; horizontalAlignment: Text.AlignRight }
                                            Label { Layout.fillWidth: true; text: H.t(root.strings, "reasoning"); color: root.theme.muted; font.pixelSize: 11 }
                                            Label { text: H.formatTokens(root.provider.reasoningTokens); color: root.theme.text; font.pixelSize: 11; horizontalAlignment: Text.AlignRight }
                                            Label { Layout.fillWidth: true; text: H.t(root.strings, "requestsLabel"); color: root.theme.muted; font.pixelSize: 11 }
                                            Label { text: String(root.provider.requests || 0); color: root.theme.text; font.pixelSize: 11; horizontalAlignment: Text.AlignRight }
                                        }
                                    }
                                }

                                ColumnLayout {
                                    visible: (root.provider.models || []).length > 0
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Label { text: H.t(root.strings, "usageByModel"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                                    Repeater {
                                        model: root.provider.models || []
                                        delegate: RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 6
                                            Label {
                                                text: modelData.model
                                                color: root.theme.text; font.pixelSize: 11
                                                Layout.fillWidth: true; elide: Text.ElideRight
                                            }
                                            Label {
                                                text: H.formatTokens(modelData.inputTokens) + " in / " + H.formatTokens(modelData.outputTokens) + " out"
                                                color: root.theme.muted; font.pixelSize: 10
                                            }
                                            Label {
                                                visible: (modelData.cost || 0) > 0
                                                text: H.formatMoney(modelData.cost, modelData.currency)
                                                color: root.theme.muted; font.pixelSize: 10
                                            }
                                        }
                                    }
                                }

                                ColumnLayout {
                                    visible: root.dailyTotals().length > 0
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Label { text: H.t(root.strings, "dailyUsage"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                                    RowLayout {
                                        id: chartRow
                                        Layout.fillWidth: true
                                        spacing: 3
                                        property var points: root.dailyTotals()
                                        property real maxVal: {
                                            var m = 0;
                                            for (var i = 0; i < points.length; ++i)
                                                m = Math.max(m, points[i].tokens, points[i].cost);
                                            return m > 0 ? m : 1;
                                        }
                                        Repeater {
                                            model: chartRow.points
                                            delegate: ColumnLayout {
                                                Layout.fillWidth: true
                                                spacing: 2
                                                property real value: Math.max(modelData.tokens, modelData.cost)
                                                Rectangle {
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 40
                                                    color: "transparent"
                                                    Rectangle {
                                                        anchors.bottom: parent.bottom
                                                        anchors.horizontalCenter: parent.horizontalCenter
                                                        width: Math.max(2, Math.min(18, parent.width))
                                                        height: Math.max(2, 40 * parent.parent.value / chartRow.maxVal)
                                                        radius: 2
                                                        color: root.theme.accent
                                                    }
                                                }
                                                Label {
                                                    text: String(modelData.date || "").substring(8, 10)
                                                    color: root.theme.muted; font.pixelSize: 8
                                                    Layout.alignment: Qt.AlignHCenter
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
        }
    }
}
