import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "helpers.js" as H

Rectangle {
    id: root
    property var theme
    property var strings
    property var provider: ({})
    property var settings: ({})
    property bool showRemaining: false
    property int countdownTick: 0
    signal clicked()

    color: theme.card
    border.color: statusSeverity === "error" ? theme.red
                  : statusSeverity === "warn" ? theme.orange : theme.border
    border.width: 1
    radius: 10
    implicitHeight: content.implicitHeight + 22
    opacity: provider.enabled === false ? 0.6 : 1.0

    readonly property string statusKey: H.shortStatusKey(provider)
    readonly property string statusSeverity: H.statusSeverity(provider)
    readonly property color statusColor: H.statusColor(provider, theme)

    function subscriptionSummary() {
        var s = root.provider.subscription || {};
        if (!s.name && !s.hasPrice && !s.renewsAt) return "";
        var parts = [];
        if (s.name && s.name !== root.provider.name) parts.push(s.name);
        if (s.hasPrice) parts.push(H.formatMoney(s.price, s.currency) + " " +
            (s.billingPeriod === "yearly" ? H.t(root.strings, "perYear") : H.t(root.strings, "perMonth")));
        if (s.renewsAt) parts.push(H.t(root.strings, "renews") + " " + H.formatDate(s.renewsAt)
            + " (" + H.countdown(s.renewsAt, root.strings, root.countdownTick) + ")");
        return parts.join(" • ");
    }

    MouseArea {
        anchors.fill: parent
        onClicked: root.clicked()
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
    }

    ColumnLayout {
        id: content
        anchors.fill: parent
        anchors.margins: 11
        spacing: 7

        RowLayout {
            Layout.fillWidth: true
            spacing: 9

            Rectangle {
                width: 30; height: 30; radius: 8
                color: H.providerColor(root.provider.type, root.theme)
                Label {
                    anchors.centerIn: parent
                    text: H.providerInitial(root.provider)
                    color: "#ffffff"; font.bold: true; font.pixelSize: 14
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Label {
                    Layout.fillWidth: true
                    text: root.provider.name || root.provider.id
                    color: root.theme.text
                    font.bold: true
                    font.pixelSize: 13
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: {
                        var bits = [];
                        if (root.provider.account) bits.push(root.provider.account);
                        if (root.provider.plan && root.provider.plan !== root.provider.name) bits.push(root.provider.plan);
                        return bits.join(" • ");
                    }
                    color: root.theme.muted
                    font.pixelSize: 10
                    elide: Text.ElideRight
                }
            }

            // Short, human status only; technical details live in Settings → Diagnostics.
            RowLayout {
                visible: root.statusKey !== "statusOk"
                spacing: 4
                Rectangle {
                    width: 7; height: 7; radius: 3.5
                    color: root.statusColor
                }
                Label {
                    text: H.t(root.strings, root.statusKey)
                    color: root.statusColor
                    font.pixelSize: 10
                    font.bold: true
                    elide: Text.ElideRight
                    Layout.maximumWidth: root.width < 430 ? 108 : 170
                }
            }
            Label {
                text: "›"
                color: root.theme.muted
                font.pixelSize: 15
            }
        }

        Label {
            objectName: "subscriptionSummaryLabel"
            Layout.fillWidth: true
            visible: text.length > 0
            text: root.subscriptionSummary()
            color: root.theme.muted
            font.pixelSize: 10
            wrapMode: Text.WordWrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }

        // Per-limit progress bars (non-interactive indicators).
        Repeater {
            model: H.visiblePercentLimits(root.provider)
            delegate: ColumnLayout {
                Layout.fillWidth: true
                spacing: 3
                property var limit: modelData
                property real shownPercent: H.displayPercent(modelData, root.showRemaining)
                property color barColor: H.colorFor(modelData.percent,
                                                    root.settings.warnThreshold || 60,
                                                    root.settings.highThreshold || 80,
                                                    root.settings.criticalThreshold || 95,
                                                    root.theme)
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label {
                        text: H.limitName(modelData.name, root.strings)
                        color: root.theme.text
                        font.pixelSize: 11
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }
                    Label {
                        text: H.formatNumber(parent.parent.shownPercent, 0) + "% "
                              + (root.showRemaining ? H.t(root.strings, "remainingWord") : H.t(root.strings, "usedWord"))
                        color: parent.parent.barColor
                        font.pixelSize: 11
                        font.bold: true
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    height: 8
                    radius: 4
                    color: root.theme.track
                    Rectangle {
                        width: parent.width * H.clamp(parent.parent.shownPercent, 0, 100) / 100
                        height: parent.height
                        radius: 4
                        color: parent.parent.barColor
                        Behavior on width { NumberAnimation { duration: 180 } }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label {
                        text: {
                            var parts = [];
                            if (modelData.unit === "percent") {
                                if (root.showRemaining && modelData.hasUsed)
                                    parts.push(H.t(root.strings, "usedLabel") + ": " + H.formatNumber(modelData.percent, 0) + "%");
                                else if (!root.showRemaining && modelData.hasRemaining)
                                    parts.push(H.t(root.strings, "remainingLabel") + ": " + H.formatNumber(modelData.remaining, 0) + "%");
                            } else {
                                if (modelData.hasRemaining)
                                    parts.push(H.t(root.strings, "remainingLabel") + ": " + H.formatAmount(modelData, modelData.remaining));
                                if (modelData.hasUsed)
                                    parts.push(H.t(root.strings, "usedLabel") + ": " + H.formatAmount(modelData, modelData.used)
                                              + (modelData.hasMax ? " / " + H.formatAmount(modelData, modelData.max) : ""));
                            }
                            return parts.join(" • ");
                        }
                        color: root.theme.muted
                        font.pixelSize: 10
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                    }
                    Label {
                        objectName: "limitCountdown"
                        visible: !!modelData.resetsAt
                        text: H.t(root.strings, "resetsIn") + " " + H.countdown(modelData.resetsAt, root.strings, root.countdownTick)
                        color: root.theme.muted
                        font.pixelSize: 10
                    }
                }
            }
        }

        // Non-percentage usage limits (for example Copilot AI credits this month).
        Repeater {
            model: H.usageOnlyLimits(root.provider)
            delegate: RowLayout {
                Layout.fillWidth: true
                spacing: 6
                Label {
                    text: H.limitName(modelData.name, root.strings)
                    color: root.theme.text
                    font.pixelSize: 11
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }
                Label {
                    text: (modelData.hasUsed ? H.t(root.strings, "usedLabel") : H.t(root.strings, "remainingLabel"))
                          + ": " + H.formatAmount(modelData, modelData.hasUsed ? modelData.used : modelData.remaining)
                    color: root.theme.text
                    font.pixelSize: 11
                    font.bold: true
                }
            }
        }

        // Token summary when the provider supplies no quota bars (for example Hermes).
        Rectangle {
            Layout.fillWidth: true
            visible: H.visiblePercentLimits(root.provider).length === 0
                     && H.usageOnlyLimits(root.provider).length === 0
                     && root.provider.hasTokens === true
            color: root.theme.cardAlt
            radius: 6
            implicitHeight: tokenCol.implicitHeight + 12
                ColumnLayout {
                id: tokenCol
                anchors.fill: parent
                anchors.margins: 6
                spacing: 2
                Label {
                    text: H.t(root.strings, "localStatistics")
                    color: root.theme.muted
                    font.pixelSize: 9
                    font.bold: true
                }
                Label {
                    text: H.t(root.strings, "inputTokens") + ": " + H.formatTokens(root.provider.inputTokens)
                          + "  •  " + H.t(root.strings, "outputTokens") + ": " + H.formatTokens(root.provider.outputTokens)
                    color: root.theme.text
                    font.pixelSize: 11
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Label {
                    text: H.t(root.strings, "modelsUsed") + ": " + (root.provider.models ? root.provider.models.length : 0)
                          + (root.provider.requests ? "  •  " + H.t(root.strings, "requestsLabel") + ": " + root.provider.requests : "")
                    color: root.theme.muted
                    font.pixelSize: 10
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
            }
        }

        // Balance and costs appear only when really reported.
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            visible: root.provider.hasBalance === true || root.provider.hasCosts === true
            Label {
                visible: root.provider.hasBalance === true
                text: H.t(root.strings, "balance") + ": "
                      + H.formatMoney(root.provider.balanceAmount, root.provider.balanceCurrency)
                color: root.theme.text; font.pixelSize: 11; font.bold: true
            }
            Label {
                visible: root.provider.hasCosts === true && H.visiblePercentLimits(root.provider).length === 0
                text: H.t(root.strings, "costThisMonth") + ": "
                      + H.formatMoney(root.provider.costMonth, root.provider.costCurrency)
                color: root.theme.muted; font.pixelSize: 10
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
        }

    }
}
