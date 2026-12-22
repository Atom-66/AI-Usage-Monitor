import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "helpers.js" as H

Rectangle {
    id: root
    color: theme.bg
    property var theme
    property var strings
    property var settings: ({})
    property var historyLoader: function (days) { return ({}) }
    property int days: 30
    property var historyData: ({})
    property string exportStatus: ""

    function reload() {
        root.historyData = root.historyLoader(root.days) || ({});
    }
    function sumField(arr, field) {
        var t = 0;
        for (var i = 0; i < (arr || []).length; ++i) t += Number(arr[i][field] || 0);
        return t;
    }
    function maxDaily() {
        var arr = root.historyData.daily || [];
        var m = 1;
        for (var i = 0; i < arr.length; ++i)
            m = Math.max(m, (arr[i].inputTokens || 0) + (arr[i].outputTokens || 0), (arr[i].cost || 0) * 1000);
        return m;
    }

    Component.onCompleted: reload()
    onDaysChanged: reload()

    ColumnLayout {
        id: histRootCol
        anchors.fill: parent
        spacing: 0
        ScrollView {
        id: histScroll
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        Item {
            width: histScroll.availableWidth
            height: innerPaddedCol.implicitHeight + 32
            ColumnLayout {
                id: innerPaddedCol
                x: 12
                y: 12
                width: parent.width - 24
                spacing: 10
    
                RowLayout {
                    Layout.fillWidth: true
                    Label { text: H.t(root.strings, "usageHistory"); color: root.theme.text; font.bold: true; font.pixelSize: 14 }
                    Item { Layout.fillWidth: true }
                    ComboBox {
                        model: [7, 30, 90]
                        currentIndex: 1
                        implicitWidth: 92
                        onActivated: root.days = model[currentIndex]
                    }
                    Label { text: H.t(root.strings, "days"); color: root.theme.muted; font.pixelSize: 11 }
                    Button {
                        text: H.t(root.strings, "refresh")
                        flat: true
                        onClicked: { root.reload(); root.exportStatus = ""; }
                    }
                }
    
                // Totals
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 8
                    rowSpacing: 8
                    Rectangle {
                        Layout.fillWidth: true; Layout.preferredWidth: 180
                        color: root.theme.card; radius: 8; border.color: root.theme.border
                        implicitHeight: 64
                        ColumnLayout {
                            anchors.fill: parent; anchors.margins: 8; spacing: 2
                            Label { text: H.t(root.strings, "totalTokens"); color: root.theme.muted; font.pixelSize: 10 }
                            Label {
                                text: H.formatTokens(root.sumField(root.historyData.daily || [], "inputTokens") + root.sumField(root.historyData.daily || [], "outputTokens"))
                                color: root.theme.text; font.pixelSize: 17; font.bold: true
                            }
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true; Layout.preferredWidth: 180
                        color: root.theme.card; radius: 8; border.color: root.theme.border
                        implicitHeight: 64
                        ColumnLayout {
                            anchors.fill: parent; anchors.margins: 8; spacing: 2
                            Label { text: H.t(root.strings, "totalCost"); color: root.theme.muted; font.pixelSize: 10 }
                            Label {
                                text: H.formatMoney(root.sumField(root.historyData.daily || [], "cost"), "USD")
                                color: root.theme.text; font.pixelSize: 17; font.bold: true
                            }
                        }
                    }
                }
    
                // Daily chart
                Rectangle {
                    Layout.fillWidth: true
                    visible: (root.historyData.daily || []).length > 0
                    color: root.theme.card; radius: 8; border.color: root.theme.border
                    implicitHeight: chartCol.implicitHeight + 16
                    ColumnLayout {
                        id: chartCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 4
                        Label { text: H.t(root.strings, "dailyUsage") + " (" + H.t(root.strings, "tokens") + ")"; color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Repeater {
                                model: root.historyData.daily || []
                                delegate: ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    property real tokens: (modelData.inputTokens || 0) + (modelData.outputTokens || 0)
                                    Item {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 70
                                        Rectangle {
                                            anchors.bottom: parent.bottom
                                            width: parent.width
                                            height: Math.max(3, 70 * tokens / root.maxDaily())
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
    
                // Per-provider comparison
                Rectangle {
                    Layout.fillWidth: true
                    visible: (root.historyData.providers || []).length > 0
                    color: root.theme.card; radius: 8; border.color: root.theme.border
                    implicitHeight: provCol.implicitHeight + 16
                    ColumnLayout {
                        id: provCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 4
                        Label { text: H.t(root.strings, "byProvider"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                        Repeater {
                            model: root.historyData.providers || []
                            delegate: RowLayout {
                                Layout.fillWidth: true
                                Label { text: modelData.provider; color: root.theme.text; font.pixelSize: 11; Layout.fillWidth: true; elide: Text.ElideRight }
                                Label { text: H.formatTokens((modelData.inputTokens || 0) + (modelData.outputTokens || 0)); color: root.theme.muted; font.pixelSize: 10 }
                                Label { visible: (modelData.cost || 0) > 0; text: H.formatMoney(modelData.cost, "USD"); color: root.theme.muted; font.pixelSize: 10 }
                            }
                        }
                    }
                }
    
                // Per-model comparison
                Rectangle {
                    Layout.fillWidth: true
                    visible: (root.historyData.models || []).length > 0
                    color: root.theme.card; radius: 8; border.color: root.theme.border
                    implicitHeight: modelCol.implicitHeight + 16
                    ColumnLayout {
                        id: modelCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 4
                        Label { text: H.t(root.strings, "byModel"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                        Repeater {
                            model: root.historyData.models || []
                            delegate: RowLayout {
                                Layout.fillWidth: true
                                Label { text: modelData.model; color: root.theme.text; font.pixelSize: 11; Layout.fillWidth: true; elide: Text.ElideRight }
                                Label { text: H.formatTokens((modelData.inputTokens || 0) + (modelData.outputTokens || 0)); color: root.theme.muted; font.pixelSize: 10 }
                                Label { visible: (modelData.cost || 0) > 0; text: H.formatMoney(modelData.cost, "USD"); color: root.theme.muted; font.pixelSize: 10 }
                            }
                        }
                    }
                }
    
                // Limit history
                Rectangle {
                    Layout.fillWidth: true
                    visible: (root.historyData.limits || []).length > 0
                    color: root.theme.card; radius: 8; border.color: root.theme.border
                    implicitHeight: limitCol.implicitHeight + 16
                    ColumnLayout {
                        id: limitCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 4
                        Label { text: H.t(root.strings, "limitHistory"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                        Repeater {
                            model: root.historyData.limits || []
                            delegate: RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                property var pts: modelData.points || []
                                property real lastPct: pts.length > 0 ? pts[pts.length - 1].percent : 0
                                Label {
                                    text: modelData.provider + " · " + H.limitName(modelData.limit, root.strings)
                                    color: root.theme.text; font.pixelSize: 11; Layout.fillWidth: true; elide: Text.ElideMiddle
                                }
                                Rectangle {
                                    width: 70; height: 6; radius: 3; color: root.theme.track
                                    Rectangle {
                                        width: parent.width * H.clamp(parent.parent.lastPct, 0, 100) / 100
                                        height: 6; radius: 3
                                        color: H.colorFor(parent.parent.lastPct, 60, 80, 95, root.theme)
                                    }
                                }
                                Label { text: H.formatNumber(parent.lastPct, 0) + "%"; color: root.theme.muted; font.pixelSize: 10 }
                            }
                        }
                    }
                }
    
                // Forecasts (clearly labelled estimates)
                Rectangle {
                    Layout.fillWidth: true
                    visible: (root.historyData.forecast || []).length > 0
                    color: root.theme.card; radius: 8; border.color: root.theme.border
                    implicitHeight: fcCol.implicitHeight + 16
                    ColumnLayout {
                        id: fcCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 4
                        Label { text: H.t(root.strings, "forecastHeading"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                        Repeater {
                            model: root.historyData.forecast || []
                            delegate: Label {
                                Layout.fillWidth: true; wrapMode: Text.WordWrap
                                color: root.theme.text; font.pixelSize: 11
                                text: modelData.provider + " · " + H.limitName(modelData.limit, root.strings) + ": "
                                      + H.t(root.strings, "estimatedExhaustion") + " "
                                      + H.formatDateTime(modelData.estimatedExhaustionAt)
                                      + " (" + H.t(root.strings, "estimate") + ")"
                            }
                        }
                    }
                }
    
                RowLayout {
                    Layout.fillWidth: true
                    Button {
                        text: H.t(root.strings, "exportHistory")
                        onClicked: root.exportStatus = controller.exportHistoryDefault(root.days)
                    }
                    Label {
                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                        text: root.exportStatus
                        color: root.exportStatus.indexOf("ERROR") === 0 ? root.theme.red : root.theme.muted
                        font.pixelSize: 10
                    }
                }
            }
        }
    }
    }
}
