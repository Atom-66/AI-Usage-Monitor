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
    signal addProviderRequested()
    signal openSettingsRequested()

    function shownProviders() {
        return H.configuredProviders(root.providers);
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            color: theme.bg
            implicitHeight: 46
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 6
                Label {
                    text: root.shownProviders().length > 0
                          ? (root.showRemaining ? H.t(root.strings, "showingRemaining") : H.t(root.strings, "showingUsed"))
                          : ""
                    visible: root.shownProviders().length > 0
                    color: root.theme.muted
                    font.pixelSize: 11
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                Item { Layout.fillWidth: true; visible: root.shownProviders().length === 0 }
                Button {
                    visible: root.shownProviders().length > 0
                    text: root.showRemaining ? H.t(root.strings, "showUsed") : H.t(root.strings, "showRemaining")
                    flat: true
                    font.pixelSize: 11
                    implicitHeight: 30
                    onClicked: root.toggleRemaining()
                }
                Button {
                    text: "+ " + H.t(root.strings, "addProviderButton")
                    flat: true
                    font.pixelSize: 11
                    implicitHeight: 30
                    onClicked: root.addProviderRequested()
                }
            }
        }

        ScrollView {
            id: usageScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            Item {
                width: usageScroll.availableWidth
                height: innerPaddedCol.implicitHeight + 28
                ColumnLayout {
                    id: innerPaddedCol
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    anchors.topMargin: 2
                    spacing: 10

                    Repeater {
                        model: root.shownProviders()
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

                    // Empty state: no unconfigured provider takes space or shows errors.
                    Rectangle {
                        visible: root.shownProviders().length === 0
                        Layout.fillWidth: true
                        Layout.topMargin: 12
                        color: root.theme.card
                        border.color: root.theme.border
                        radius: 10
                        implicitHeight: emptyCol.implicitHeight + 32
                        ColumnLayout {
                            id: emptyCol
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 16
                            spacing: 8
                            Label {
                                text: H.t(root.strings, "noConfiguredProvidersTitle")
                                color: root.theme.text
                                font.pixelSize: 15
                                font.bold: true
                                horizontalAlignment: Text.AlignHCenter
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                            }
                            Label {
                                text: H.t(root.strings, "noConfiguredProvidersText")
                                color: root.theme.muted
                                font.pixelSize: 11
                                wrapMode: Text.WordWrap
                                horizontalAlignment: Text.AlignHCenter
                                Layout.fillWidth: true
                            }
                            RowLayout {
                                Layout.alignment: Qt.AlignHCenter
                                spacing: 8
                                Button {
                                    text: H.t(root.strings, "configureNow")
                                    highlighted: true
                                    onClicked: root.addProviderRequested()
                                }
                                Button {
                                    text: H.t(root.strings, "openSettings")
                                    flat: true
                                    onClicked: root.openSettingsRequested()
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
