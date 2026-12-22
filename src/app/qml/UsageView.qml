import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "helpers.js" as H

Rectangle {
    id: root
    color: theme.bg
    property var theme
    property var strings
    property var providers: []
    property var settings: ({})
    property bool showRemaining: false
    signal toggleRemaining()
    signal providerSelected(string providerId)

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            color: theme.bg
            implicitHeight: 44
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                Label {
                    text: root.showRemaining ? H.t(root.strings, "showingRemaining") : H.t(root.strings, "showingUsed")
                    color: root.theme.muted
                    font.pixelSize: 12
                }
                Item { Layout.fillWidth: true }
                Button {
                    text: root.showRemaining ? H.t(root.strings, "showUsed") : H.t(root.strings, "showRemaining")
                    flat: true
                    font.pixelSize: 12
                    onClicked: root.toggleRemaining()
                }
            }
        }

        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            Item {
                width: root.width
                height: innerPaddedCol.implicitHeight + 4 + 16
                ColumnLayout {
                    id: innerPaddedCol
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    anchors.topMargin: 4
                    spacing: 10
    
                    Repeater {
                        model: root.providers
                        delegate: ProviderRow {
                            Layout.fillWidth: true
                            theme: root.theme
                            strings: root.strings
                            provider: modelData
                            settings: root.settings
                            showRemaining: root.showRemaining
                            onClicked: root.providerSelected(modelData.id)
                        }
                    }
    
                    Label {
                        visible: root.providers.length === 0
                        Layout.fillWidth: true
                        Layout.topMargin: 30
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        color: root.theme.muted
                        text: H.t(root.strings, "noProviders")
                    }
                }
            }
        }
    }
}
