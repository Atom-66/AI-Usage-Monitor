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
    signal clicked()

    color: theme.card
    border.color: theme.border
    border.width: 1
    radius: 10
    implicitHeight: content.implicitHeight + 22

    MouseArea {
        anchors.fill: parent
        onClicked: root.clicked()
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
    }

    ColumnLayout {
        id: content
        anchors.fill: parent
        anchors.margins: 12
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Rectangle {
                width: 34
                height: 34
                radius: 9
                color: H.providerColor(root.provider.type, root.theme)
                Label {
                    anchors.centerIn: parent
                    text: H.providerInitial(root.provider)
                    color: "#ffffff"
                    font.bold: true
                    font.pixelSize: 15
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 1
                RowLayout {
                    spacing: 6
                    Label {
                        text: root.provider.name || root.provider.id
                        color: root.theme.text
                        font.bold: true
                        font.pixelSize: 14
                    }
                    Rectangle {
                        visible: !!root.provider.subscription && root.provider.subscription.source !== "unavailable"
                        radius: 4
                        color: root.theme.cardAlt
                        border.color: root.theme.border
                        implicitWidth: subSrc.implicitWidth + 14
                        implicitHeight: subSrc.implicitHeight + 3
                        Label {
                            id: subSrc
                            anchors.centerIn: parent
                            font.pixelSize: 9
                            color: root.theme.muted
                            text: root.provider.subscription ? H.t(root.strings, "src_" + String(root.provider.subscription.source).replace("+", "_")) : ""
                        }
                    }
                }
                Label {
                    text: {
                        var bits = [];
                        if (root.provider.account) bits.push(root.provider.account);
                        if (root.provider.plan && root.provider.plan !== root.provider.name) bits.push(root.provider.plan);
                        return bits.join(" • ");
                    }
                    visible: text.length > 0
                    color: root.theme.muted
                    font.pixelSize: 11
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
            }

            Rectangle {
                radius: 5
                color: root.theme.cardAlt
                border.color: H.badgeColor(root.provider.confidence, root.theme)
                implicitWidth: badgeLabel.implicitWidth + 10
                implicitHeight: badgeLabel.implicitHeight + 4
                Label {
                    id: badgeLabel
                    anchors.centerIn: parent
                    text: H.badgeLabel(root.provider.confidence, root.provider.subscription ? root.provider.subscription.source : "", root.strings)
                    font.pixelSize: 9
                    font.bold: true
                    color: H.badgeColor(root.provider.confidence, root.theme)
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            visible: !!root.provider.subscription && (root.provider.subscription.name || root.provider.subscription.hasPrice || root.provider.subscription.renewsAt)
            Label {
                text: {
                    var s = root.provider.subscription || {};
                    var parts = [];
                    if (s.name) parts.push(s.name);
                    if (s.hasPrice) parts.push(H.formatMoney(s.price, s.currency) + " " + (s.billingPeriod === "yearly" ? H.t(root.strings, "perYear") : H.t(root.strings, "perMonth")));
                    return parts.join(" • ");
                }
                color: root.theme.muted
                font.pixelSize: 11
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            Label {
                visible: !!(root.provider.subscription && root.provider.subscription.renewsAt)
                text: H.t(root.strings, "renews") + " " + H.formatDate(root.provider.subscription ? root.provider.subscription.renewsAt : "") + " (" + H.countdown(root.provider.subscription ? root.provider.subscription.renewsAt : "") + ")"
                color: root.theme.muted
                font.pixelSize: 10
            }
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
                        font.pixelSize: 12
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }
                    Label {
                        text: H.formatNumber(parent.parent.shownPercent, 0) + "% " + (root.showRemaining ? H.t(root.strings, "remainingWord") : H.t(root.strings, "usedWord"))
                        color: parent.parent.barColor
                        font.pixelSize: 12
                        font.bold: true
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    height: 9
                    radius: 4.5
                    color: root.theme.track
                    Rectangle {
                        width: parent.width * H.clamp(parent.parent.shownPercent, 0, 100) / 100
                        height: parent.height
                        radius: 4.5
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
                            if (modelData.hasRemaining)
                                parts.push(H.t(root.strings, "remainingLabel") + ": " + H.formatAmount(modelData, modelData.remaining));
                            if (modelData.hasMax && modelData.max > 0 && modelData.unit !== "percent")
                                parts.push(H.t(root.strings, "usedLabel") + ": " + H.formatAmount(modelData, modelData.used) + " / " + H.formatAmount(modelData, modelData.max));
                            if (modelData.note) parts.push(modelData.note);
                            return parts.join(" • ");
                        }
                        color: root.theme.muted
                        font.pixelSize: 10
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }
                    Label {
                        visible: !!modelData.resetsAt
                        text: H.t(root.strings, "resetsIn") + " " + H.countdown(modelData.resetsAt)
                        color: root.theme.muted
                        font.pixelSize: 10
                    }
                }
            }
        }

        // Non-percentage usage limits (e.g. Copilot AI credits this month).
        Repeater {
            model: H.usageOnlyLimits(root.provider)
            delegate: RowLayout {
                Layout.fillWidth: true
                spacing: 6
                property var limit: modelData
                Label {
                    text: H.limitName(modelData.name, root.strings)
                    color: root.theme.text
                    font.pixelSize: 12
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                }
                Label {
                    text: H.formatAmount(modelData, modelData.used)
                    color: root.theme.text
                    font.pixelSize: 12
                    font.bold: true
                }
            }
        }

        // Token summary when the provider supplies no quota bars (e.g. Hermes).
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
                    text: H.t(root.strings, "inputTokens") + ": " + H.formatTokens(root.provider.inputTokens)
                          + "  •  " + H.t(root.strings, "outputTokens") + ": " + H.formatTokens(root.provider.outputTokens)
                    color: root.theme.text
                    font.pixelSize: 11
                }
                Label {
                    text: H.t(root.strings, "modelsUsed") + ": " + (root.provider.models ? root.provider.models.length : 0)
                          + (root.provider.requests ? "  •  " + H.t(root.strings, "requestsLabel") + ": " + root.provider.requests : "")
                    color: root.theme.muted
                    font.pixelSize: 10
                }
            }
        }

        Label {
            Layout.fillWidth: true
            visible: H.visiblePercentLimits(root.provider).length === 0
                     && H.usageOnlyLimits(root.provider).length === 0
                     && root.provider.hasTokens !== true
            text: root.provider.unavailable && root.provider.unavailable.length > 0
                  ? H.t(root.strings, "unavailable") + ": " + String(root.provider.unavailable[0]).split(": ").slice(1).join(": ")
                  : H.t(root.strings, "noData")
            color: root.theme.muted
            font.pixelSize: 11
            wrapMode: Text.WordWrap
        }

        Label {
            Layout.fillWidth: true
            visible: !!root.provider.error && (root.provider.unavailable || []).length === 0
            text: root.provider.error || ""
            color: root.theme.orange
            font.pixelSize: 10
            wrapMode: Text.WordWrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Rectangle {
                width: 7
                height: 7
                radius: 3.5
                color: root.provider.connection === "online" ? root.theme.green
                       : root.provider.connection === "degraded" ? root.theme.yellow
                       : root.provider.connection === "error" ? root.theme.red : root.theme.muted
            }
            Label {
                text: root.provider.source || ""
                color: root.theme.muted
                font.pixelSize: 10
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            Label {
                text: root.provider.updatedAt ? H.formatAgo(root.provider.updatedAt) + " " + H.t(root.strings, "ago") : H.t(root.strings, "never")
                color: root.theme.muted
                font.pixelSize: 10
            }
            Label {
                text: "›"
                color: root.theme.muted
                font.pixelSize: 15
            }
        }
    }
}
