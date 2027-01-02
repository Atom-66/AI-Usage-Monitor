import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "helpers.js" as H

Rectangle {
    id: root
    property var scrollItem: usageScroll.contentItem
    color: theme.bg
    property var theme
    property var strings
    property var providers: []
    property var settings: ({})
    property bool showRemaining: false
    property int countdownTick: 0
    signal toggleRemaining()
    signal providerSelected(string providerId)
    signal addProviderRequested()
    signal openSettingsRequested()

    function shownProviders() {
        return H.configuredProviders(root.providers);
    }
    function syncProviders() {
        var list = root.shownProviders();
        for (var i = 0; i < list.length; ++i) {
            var json = JSON.stringify(list[i]);
            if (i < providerModel.count) {
                providerModel.setProperty(i, "providerId", list[i].id);
                providerModel.setProperty(i, "providerJson", json);
            } else {
                providerModel.append({ providerId: list[i].id, providerJson: json });
            }
        }
        while (providerModel.count > list.length)
            providerModel.remove(providerModel.count - 1);
    }
    onProvidersChanged: syncProviders()
    Component.onCompleted: syncProviders()

    ListModel { id: providerModel }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            color: theme.bg
            implicitHeight: topRow.implicitHeight + 14
            RowLayout {
                id: topRow
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                anchors.topMargin: 7
                spacing: 6
                Label {
                    objectName: "usageShowingLabel"
                    text: root.shownProviders().length > 0
                          ? (root.width < 470 ? H.t(root.strings, "showingLimitsShort")
                                              : (root.showRemaining ? H.t(root.strings, "showingRemaining") : H.t(root.strings, "showingUsed")))
                          : ""
                    visible: root.shownProviders().length > 0
                    color: root.theme.muted
                    font.pixelSize: root.width < 470 ? 10 : 11
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                }
                Button {
                    visible: root.shownProviders().length > 0
                    text: root.showRemaining ? H.t(root.strings, "showUsed") : H.t(root.strings, "showRemaining")
                    flat: true
                    font.pixelSize: 10
                    implicitHeight: 28
                    padding: 4
                    onClicked: root.toggleRemaining()
                }
                Button {
                    text: "+ " + H.t(root.strings, "addProviderButton")
                    flat: true
                    font.pixelSize: 10
                    implicitHeight: 28
                    padding: 4
                    onClicked: root.addProviderRequested()
                }
            }
        }

        ScrollView {
            id: usageScroll
                    focus: visible
            activeFocusOnTab: true
            Keys.onPressed: function(event) {
                if (H.handleScrollKeys(event, usageScroll.contentItem)) event.accepted = true
            }
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            contentHeight: usageContent.height
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ScrollBar.vertical.policy: contentHeight > height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
            Item {
                id: usageContent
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

                    ListView {
                        id: providerList
                        objectName: "usageProviderList"
                        Layout.fillWidth: true
                        Layout.preferredHeight: contentHeight
                        interactive: false
                        spacing: 10
                        boundsBehavior: Flickable.StopAtBounds
                        model: providerModel
                        delegate: ProviderRow {
                            width: providerList.width
                            theme: root.theme
                            strings: root.strings
                            provider: {
                                var p = ({});
                                try { p = JSON.parse(providerJson || "{}"); } catch (e) {}
                                return p;
                            }
                            settings: root.settings
                            showRemaining: root.showRemaining
                            countdownTick: root.countdownTick
                            onClicked: root.providerSelected(providerId)
                        }
                    }

                    // Empty state: no unconfigured provider takes space or shows errors.
                    Rectangle {
                        objectName: "usageEmptyState"
                        visible: providerModel.count === 0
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
                                objectName: "usageEmptyTitle"
                                text: H.t(root.strings, "noConfiguredProvidersTitle")
                                color: root.theme.text
                                font.pixelSize: 15
                                font.bold: true
                                horizontalAlignment: Text.AlignHCenter
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                            }
                            Label {
                                objectName: "usageEmptyText"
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
                                PrimaryButton {
                                    theme: root.theme
                                    text: H.t(root.strings, "configureNow")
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
