import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "helpers.js" as H

Rectangle {
    id: root
    property var scrollItem: histScroll.contentItem
    color: theme.bg
    property var theme
    property var strings
    property var settings: ({})
    property int days: 30
    property var historyData: ({})
    property var dailyChart: []
    property string costTotalText: "$0.00"
    property string exportStatus: ""
    property bool exportError: false
    property bool exporting: false
    property bool loading: false
    property string errorText: ""

    function reload() {
        root.loading = true;
        root.errorText = "";
        controller.history(root.days);
    }

    Connections {
        target: controller
        function onHistoryReady(days, json, error) {
            if (days !== root.days) return;
            root.loading = false;
            if (error && error.length > 0) {
                root.errorText = H.t(root.strings, "historyLoadFailed") + error;
                root.historyData = ({});
                root.dailyChart = [];
                root.costTotalText = root.buildCostTotalText();
                return;
            }
            root.errorText = "";
            try {
                root.historyData = JSON.parse(json || "{}");
            } catch (e) {
                root.historyData = ({});
                root.errorText = H.t(root.strings, "historyLoadFailed") + String(e);
            }
            root.dailyChart = root.buildDailyChart();
            root.costTotalText = root.buildCostTotalText();
        }
        function onExportHistoryFinished(success, message) {
            root.exporting = false;
            root.exportError = !success;
            root.exportStatus = message;
        }
    }
    function sumField(arr, field) {
        var t = 0;
        for (var i = 0; i < (arr || []).length; ++i) t += Number(arr[i][field] || 0);
        return t;
    }
    function buildDailyChart() {
        var arr = root.historyData.daily || [];
        var out = [];
        var idx = {};
        for (var i = 0; i < arr.length; ++i) {
            var day = String(arr[i].date || "");
            if (!(day in idx)) {
                idx[day] = out.length;
                out.push({date: day, inputTokens: 0, outputTokens: 0, requests: 0});
            }
            var entry = out[idx[day]];
            entry.inputTokens += Number(arr[i].inputTokens || 0);
            entry.outputTokens += Number(arr[i].outputTokens || 0);
            entry.requests += Number(arr[i].requests || 0);
        }
        return out;
    }
    function buildCostTotalText() {
        var arr = root.historyData.daily || [];
        var totals = {};
        for (var i = 0; i < arr.length; ++i) {
            var cur = String(arr[i].currency || "USD").toUpperCase();
            totals[cur] = (totals[cur] || 0) + Number(arr[i].cost || 0);
        }
        var keys = Object.keys(totals).sort();
        if (keys.length === 0) return H.formatMoney(0, "USD");
        var parts = [];
        for (var k = 0; k < keys.length; ++k)
            parts.push(H.formatMoney(totals[keys[k]], keys[k]));
        return parts.join(" + ");
    }
    function maxDaily() {
        var arr = root.dailyChart || [];
        var m = 1;
        for (var i = 0; i < arr.length; ++i)
            m = Math.max(m, (arr[i].inputTokens || 0) + (arr[i].outputTokens || 0));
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
                    focus: visible
        activeFocusOnTab: true
        Keys.onPressed: function(event) {
            if (H.handleScrollKeys(event, histScroll.contentItem)) event.accepted = true
        }
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        contentWidth: availableWidth
        contentHeight: histContent.height
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ScrollBar.vertical.policy: contentHeight > height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded

        Item {
            id: histContent
            width: histScroll.availableWidth
            height: innerPaddedCol.implicitHeight + 28
            ColumnLayout {
                id: innerPaddedCol
                x: 12
                y: 12
                width: parent.width - 24
                spacing: 10
    
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label {
                        text: H.t(root.strings, "usageHistory")
                        color: root.theme.text
                        font.bold: true
                        font.pixelSize: 14
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                    }
                    BusyIndicator {
                        visible: root.loading
                        running: root.loading
                        Layout.preferredWidth: 18
                        Layout.preferredHeight: 18
                        padding: 0
                    }
                    ComboBox {
                        model: [7, 30, 90]
                        currentIndex: 1
                        implicitWidth: 72
                        implicitHeight: 30
                        onActivated: root.days = model[currentIndex]
                    }
                    Label { text: H.t(root.strings, "days"); color: root.theme.muted; font.pixelSize: 11 }
                    ToolButton {
                        text: "↻"
                        implicitWidth: 30
                        implicitHeight: 30
                        ToolTip.visible: hovered
                        ToolTip.text: H.t(root.strings, "refresh")
                        onClicked: { root.reload(); root.exportStatus = ""; }
                    }
                }

                Label {
                    Layout.fillWidth: true
                    visible: root.errorText.length > 0
                    wrapMode: Text.WordWrap
                    text: root.errorText
                    color: root.theme.red
                    font.pixelSize: 10
                }
    
                // Totals
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 8
                    rowSpacing: 8
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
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
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        color: root.theme.card; radius: 8; border.color: root.theme.border
                        implicitHeight: 64
                        ColumnLayout {
                            anchors.fill: parent; anchors.margins: 8; spacing: 2
                            Label { text: H.t(root.strings, "totalCost"); color: root.theme.muted; font.pixelSize: 10 }
                            Label {
                                text: root.costTotalText
                                color: root.theme.text; font.pixelSize: 17; font.bold: true
                                elide: Text.ElideRight
                                Layout.fillWidth: true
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
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Label {
                                Layout.fillWidth: true
                                text: H.t(root.strings, "dailyUsage") + " (" + H.t(root.strings, "tokens") + ")"
                                color: root.theme.muted; font.pixelSize: 10; font.bold: true
                                elide: Text.ElideRight
                            }
                            Label {
                                text: "max " + H.formatTokens(root.maxDaily())
                                color: root.theme.muted; font.pixelSize: 9
                            }
                        }
                        Item {
                            Layout.fillWidth: true
                            Layout.preferredHeight: 72
                            Rectangle { x: 0; y: 1; width: parent.width; height: 1; color: root.theme.border }
                            Rectangle { x: 0; y: Math.round(parent.height * 0.5); width: parent.width; height: 1; color: root.theme.border; opacity: 0.55 }
                            Rectangle { x: 0; y: parent.height - 1; width: parent.width; height: 1; color: root.theme.border }
                            RowLayout {
                                anchors.fill: parent
                                spacing: 2
                                Repeater {
                                    model: root.dailyChart
                                    delegate: Item {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        property real tokens: (modelData.inputTokens || 0) + (modelData.outputTokens || 0)
                                        Rectangle {
                                            anchors.horizontalCenter: parent.horizontalCenter
                                            anchors.bottom: parent.bottom
                                            width: Math.max(2, Math.min(28, parent.width * 0.78))
                                            height: Math.max(2, (parent.height - 2) * tokens / root.maxDaily())
                                            radius: 2
                                            color: root.theme.accent
                                        }
                                        MouseArea {
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            ToolTip.visible: containsMouse
                                            ToolTip.text: String(modelData.date || "") + " · " + H.formatTokens(tokens)
                                        }
                                    }
                                }
                            }
                        }
                        RowLayout {
                            id: dayLabels
                            Layout.fillWidth: true
                            spacing: 2
                            Repeater {
                                model: root.dailyChart
                                delegate: Label {
                                    Layout.fillWidth: true
                                    visible: root.dailyChart.length <= 31 || (index % 5 === 0)
                                    horizontalAlignment: Text.AlignHCenter
                                    text: String(modelData.date || "").substring(8, 10)
                                    color: root.theme.muted
                                    font.pixelSize: 8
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
                                Label { visible: (modelData.cost || 0) > 0; text: H.formatMoney(modelData.cost, modelData.currency || "USD"); color: root.theme.muted; font.pixelSize: 10 }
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
                                Label { visible: (modelData.cost || 0) > 0; text: H.formatMoney(modelData.cost, modelData.currency || "USD"); color: root.theme.muted; font.pixelSize: 10 }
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
                        enabled: !root.exporting
                        onClicked: {
                            if (root.exporting) return;
                            root.exporting = true;
                            root.exportError = false;
                            root.exportStatus = H.t(root.strings, "exportingHistory");
                            controller.exportHistoryDefault(root.days);
                        }
                    }
                    BusyIndicator {
                        visible: root.exporting
                        running: root.exporting
                        Layout.preferredWidth: 18
                        Layout.preferredHeight: 18
                        padding: 0
                    }
                    Label {
                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                        visible: text.length > 0
                        text: root.exportStatus
                        color: root.exportError ? root.theme.red : root.theme.muted
                        font.pixelSize: 10
                    }
                }
            }
        }
    }
    }
}
