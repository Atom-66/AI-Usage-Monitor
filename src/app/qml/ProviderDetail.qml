import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "helpers.js" as H

Rectangle {
    id: root
    color: theme.bg
    property var theme
    property var strings
    property var provider: ({})
    property var settings: ({})
    property bool showRemaining: false
    signal toggleRemaining()
    signal back()
    signal hideLimit(string limitId, bool hide)
    signal editSubscription(string providerId)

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

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            color: theme.card
            border.color: theme.border
            border.width: 1
            implicitHeight: 52
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 10
                Button { text: "‹ " + H.t(root.strings, "back"); flat: true; onClicked: root.back() }
                Item { Layout.fillWidth: true }
                Button {
                    visible: root.provider.type !== ""
                    text: H.t(root.strings, "editSubscription")
                    flat: true
                    font.pixelSize: 11
                    onClicked: root.editSubscription(root.provider.id)
                }
            }
        }

        ScrollView {
            id: providerDetailScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

            Item {
                width: providerDetailScroll.availableWidth
                height: innerPaddedCol.implicitHeight + 12 + 36
                ColumnLayout {
                    id: innerPaddedCol
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    anchors.topMargin: 12
                    spacing: 10
    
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
                            Label { text: root.provider.name || ""; color: root.theme.text; font.bold: true; font.pixelSize: 16 }
                            Label {
                                text: [root.provider.account, root.provider.plan].filter(function (x) { return !!x && x !== root.provider.name; }).join(" • ")
                                visible: text.length > 0
                                color: root.theme.muted; font.pixelSize: 11
                                elide: Text.ElideRight; Layout.fillWidth: true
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
    
                    // One short human status; raw errors are shown only in Settings → Diagnostics.
                    Rectangle {
                        visible: H.shortStatusKey(root.provider) !== "statusOk"
                        Layout.fillWidth: true
                        color: root.theme.card; radius: 8
                        border.color: H.statusColor(root.provider, root.theme)
                        implicitHeight: statusRow.implicitHeight + 12
                        RowLayout {
                            id: statusRow
                            anchors.fill: parent; anchors.margins: 6; spacing: 6
                            Rectangle { width: 8; height: 8; radius: 4; color: H.statusColor(root.provider, root.theme) }
                            Label {
                                Layout.fillWidth: true; wrapMode: Text.WordWrap
                                text: H.shortStatusText(root.provider, root.strings)
                                color: H.statusColor(root.provider, root.theme)
                                font.pixelSize: 11; font.bold: true
                            }
                        }
                    }

                    // Subscription block
                    Rectangle {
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
                                text: {
                                    var s = root.provider.subscription || {};
                                    if (!s.name) return H.t(root.strings, "unavailable");
                                    if (s.name === root.provider.name) {
                                        if (!s.status || s.status === "unknown" || s.status === "active")
                                            return H.t(root.strings, "subscriptionActive");
                                        return s.status;
                                    }
                                    var bits = [s.name];
                                    if (s.status && s.status !== "unknown") bits.push("(" + s.status + ")");
                                    return bits.join(" ");
                                }
                                color: root.theme.text; font.pixelSize: 12
                            }
                            Label {
                                visible: !!(root.provider.subscription && root.provider.subscription.hasPrice)
                                text: H.formatMoney(root.provider.subscription ? root.provider.subscription.price : null,
                                                    root.provider.subscription ? root.provider.subscription.currency : "USD")
                                      + ((root.provider.subscription && root.provider.subscription.billingPeriod === "yearly")
                                         ? " " + H.t(root.strings, "perYear") : " " + H.t(root.strings, "perMonth"))
                                color: root.theme.text; font.pixelSize: 12
                            }
                            Label {
                                visible: !!(root.provider.subscription && root.provider.subscription.renewsAt)
                                text: H.t(root.strings, "renews") + ": " + H.formatDate(root.provider.subscription ? root.provider.subscription.renewsAt : "")
                                      + " (" + H.t(root.strings, "in") + " " + H.countdown(root.provider.subscription ? root.provider.subscription.renewsAt : "") + ")"
                                color: root.theme.muted; font.pixelSize: 11
                            }
                            Label {
                                visible: !!(root.provider.subscription && root.provider.subscription.expiresAt)
                                text: H.t(root.strings, "expires") + ": " + H.formatDate(root.provider.subscription ? root.provider.subscription.expiresAt : "")
                                color: root.theme.muted; font.pixelSize: 11
                            }
                            Label {
                                visible: !!(root.provider.subscription && root.provider.subscription.note)
                                text: root.provider.subscription ? (root.provider.subscription.note || "") : ""
                                color: root.theme.muted; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true
                            }
                            Label {
                                visible: !!(root.provider.subscription && root.provider.subscription.source)
                                text: H.t(root.strings, "source") + ": " + H.t(root.strings, "src_" + String(root.provider.subscription ? root.provider.subscription.source : "").replace("+", "_"))
                                color: root.theme.muted; font.pixelSize: 10
                            }
                        }
                    }
    
                    // Limits
                    RowLayout {
                        Layout.fillWidth: true
                        Label { text: H.t(root.strings, "limits"); color: root.theme.text; font.bold: true; font.pixelSize: 13 }
                        Item { Layout.fillWidth: true }
                        Button {
                            flat: true; font.pixelSize: 11
                            text: root.showRemaining ? H.t(root.strings, "showUsed") : H.t(root.strings, "showRemaining")
                            onClicked: root.toggleRemaining()
                        }
                    }
                    Label {
                        visible: (root.provider.limits || []).length === 0
                        text: H.t(root.strings, "noLimitData")
                        color: root.theme.muted; font.pixelSize: 11
                    }
                    Repeater {
                        model: root.provider.limits || []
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
                                    Label {
                                        text: H.limitName(modelData.name, root.strings)
                                        color: root.theme.text; font.pixelSize: 12; font.bold: true
                                        Layout.fillWidth: true; elide: Text.ElideRight
                                    }
                                    Label {
                                        visible: modelData.hasPercent
                                        text: H.formatNumber(H.displayPercent(modelData, root.showRemaining), 1) + "% "
                                              + (root.showRemaining ? H.t(root.strings, "remainingWord") : H.t(root.strings, "usedWord"))
                                        color: parent.parent.parent.barColor; font.pixelSize: 11; font.bold: true
                                    }
                                    Button {
                                        flat: true; font.pixelSize: 10; implicitHeight: 22
                                        text: modelData.hidden ? H.t(root.strings, "show") : H.t(root.strings, "hide")
                                        onClicked: root.hideLimit(modelData.id, !modelData.hidden)
                                    }
                                }
                                Rectangle {
                                    visible: modelData.hasPercent
                                    Layout.fillWidth: true
                                    height: 10; radius: 5; color: root.theme.track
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
                                        if (root.showRemaining) {
                                            if (modelData.hasUsed) bits.push(H.t(root.strings, "usedLabel") + ": " + H.formatAmount(modelData, modelData.used) + (modelData.hasMax ? " / " + H.formatAmount(modelData, modelData.max) : ""));
                                        } else if (modelData.hasRemaining) {
                                            bits.push(H.t(root.strings, "remainingLabel") + ": " + H.formatAmount(modelData, modelData.remaining));
                                        }
                                        if (modelData.resetsAt) bits.push(H.t(root.strings, "resetsIn") + " " + H.countdown(modelData.resetsAt) + " (" + H.formatDateTime(modelData.resetsAt) + ")");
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
    
                    // Balance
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
                                text: H.formatMoney(root.provider.balanceAmount, root.provider.balanceCurrency)
                                color: root.theme.text; font.pixelSize: 18; font.bold: true
                            }
                            Label {
                                text: H.t(root.strings, "source") + ": " + (root.provider.balanceSource || "—")
                                color: root.theme.muted; font.pixelSize: 10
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
                                columns: 3; columnSpacing: 14; rowSpacing: 2
                                Label { text: H.t(root.strings, "today"); color: root.theme.muted; font.pixelSize: 11 }
                                Label { text: H.t(root.strings, "thisWeek"); color: root.theme.muted; font.pixelSize: 11 }
                                Label { text: H.t(root.strings, "thisMonth"); color: root.theme.muted; font.pixelSize: 11 }
                                Label { text: H.formatMoney(root.provider.costToday, root.provider.costCurrency); color: root.theme.text; font.pixelSize: 13; font.bold: true }
                                Label { text: H.formatMoney(root.provider.costWeek, root.provider.costCurrency); color: root.theme.text; font.pixelSize: 13; font.bold: true }
                                Label { text: H.formatMoney(root.provider.costMonth, root.provider.costCurrency); color: root.theme.text; font.pixelSize: 13; font.bold: true }
                            }
                        }
                    }
    
                    // Tokens
                    Rectangle {
                        visible: root.provider.hasTokens === true
                        Layout.fillWidth: true
                        color: root.theme.card; radius: 8; border.color: root.theme.border
                        implicitHeight: tokCol.implicitHeight + 16
                        ColumnLayout {
                            id: tokCol
                            anchors.fill: parent; anchors.margins: 8; spacing: 3
                            Label { text: H.t(root.strings, "tokens"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                            GridLayout {
                                Layout.fillWidth: true
                                columns: 2; columnSpacing: 18; rowSpacing: 2
                                Label { Layout.fillWidth: true; text: H.t(root.strings, "inputTokens"); color: root.theme.muted; font.pixelSize: 11 }
                                Label { Layout.fillWidth: true; horizontalAlignment: Text.AlignRight; text: H.formatTokens(root.provider.inputTokens); color: root.theme.text; font.pixelSize: 11; font.bold: true }
                                Label { Layout.fillWidth: true; text: H.t(root.strings, "outputTokens"); color: root.theme.muted; font.pixelSize: 11 }
                                Label { Layout.fillWidth: true; horizontalAlignment: Text.AlignRight; text: H.formatTokens(root.provider.outputTokens); color: root.theme.text; font.pixelSize: 11; font.bold: true }
                                Label { Layout.fillWidth: true; text: H.t(root.strings, "cacheRead"); color: root.theme.muted; font.pixelSize: 11 }
                                Label { Layout.fillWidth: true; horizontalAlignment: Text.AlignRight; text: H.formatTokens(root.provider.cacheReadTokens); color: root.theme.text; font.pixelSize: 11 }
                                Label { Layout.fillWidth: true; text: H.t(root.strings, "reasoning"); color: root.theme.muted; font.pixelSize: 11 }
                                Label { Layout.fillWidth: true; horizontalAlignment: Text.AlignRight; text: H.formatTokens(root.provider.reasoningTokens); color: root.theme.text; font.pixelSize: 11 }
                                Label { Layout.fillWidth: true; text: H.t(root.strings, "requestsLabel"); color: root.theme.muted; font.pixelSize: 11 }
                                Label { Layout.fillWidth: true; horizontalAlignment: Text.AlignRight; text: String(root.provider.requests || 0); color: root.theme.text; font.pixelSize: 11 }
                            }
                        }
                    }
    
                    // Models
                    Rectangle {
                        visible: (root.provider.models || []).length > 0
                        Layout.fillWidth: true
                        color: root.theme.card; radius: 8; border.color: root.theme.border
                        implicitHeight: modelsCol.implicitHeight + 16
                        ColumnLayout {
                            id: modelsCol
                            anchors.fill: parent; anchors.margins: 8; spacing: 4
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
                    }
    
                    // Daily mini chart
                    Rectangle {
                        visible: root.dailyTotals().length > 0
                        Layout.fillWidth: true
                        color: root.theme.card; radius: 8; border.color: root.theme.border
                        implicitHeight: chartCol.implicitHeight + 16
                        ColumnLayout {
                            id: chartCol
                            anchors.fill: parent; anchors.margins: 8; spacing: 4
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
                                            Layout.preferredHeight: 44
                                            color: "transparent"
                                            Rectangle {
                                                anchors.bottom: parent.bottom
                                                height: Math.max(2, 44 * parent.parent.value / chartRow.maxVal)
                                                radius: 2
                                                color: root.theme.accent
                                            }
                                        }
                                        Label {
                                            text: modelData.date.substring(8, 10)
                                            color: root.theme.muted; font.pixelSize: 8
                                            Layout.alignment: Qt.AlignHCenter
                                        }
                                    }
                                }
                            }
                        }
                    }
    
                    // Details
                    Rectangle {
                        visible: (root.provider.details || []).length > 0
                        Layout.fillWidth: true
                        color: root.theme.card; radius: 8; border.color: root.theme.border
                        implicitHeight: detCol.implicitHeight + 16
                        ColumnLayout {
                            id: detCol
                            anchors.fill: parent; anchors.margins: 8; spacing: 3
                            Label { text: H.t(root.strings, "additionalDetails"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                            Repeater {
                                model: root.provider.details || []
                                delegate: Label {
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                                    text: "• " + modelData
                                    color: root.theme.text; font.pixelSize: 11
                                }
                            }
                        }
                    }
    
                    Label {
                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                        color: root.theme.muted; font.pixelSize: 10
                        text: H.t(root.strings, "source") + ": " + (root.provider.source || "—")
                              + " • " + H.t(root.strings, "confidence") + ": " + (root.provider.confidence || "—")
                              + " • " + H.t(root.strings, "updated") + ": " + H.formatDateTime(root.provider.updatedAt)
                    }
                }
            }
        }
    }
}
