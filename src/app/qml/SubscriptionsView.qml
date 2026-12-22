import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "helpers.js" as H

Rectangle {
    id: root
    property var scrollItem: subsScroll.contentItem
    color: theme.bg
    property var theme
    property var strings
    property var settings: ({})
    property var providers: []
    property var subscriptions: ({})
    signal updateProvider(string providerId, var patch)

    property string editProviderId: ""
    property var editForm: ({ name: "", price: "", currency: "USD", billingPeriod: "monthly", renewsAt: "", expiresAt: "", status: "active", enabled: true })

    function loadForm(providerId) {
        root.editProviderId = providerId;
        var found = null;
        var settingsProviders = (root.settings && root.settings.providers) ? root.settings.providers : [];
        for (var i = 0; i < settingsProviders.length; ++i)
            if (settingsProviders[i].id === providerId) found = settingsProviders[i];
        var msRaw = (found && found.manualSubscription) ? found.manualSubscription : {};
        var ms = {
            name: msRaw.name || "",
            price: msRaw.price !== undefined && msRaw.price !== null ? String(msRaw.price) : "",
            currency: msRaw.currency || "USD",
            billingPeriod: msRaw.billingPeriod || "monthly",
            renewsAt: msRaw.renewsAt ? String(msRaw.renewsAt).substring(0, 10) : "",
            expiresAt: msRaw.expiresAt ? String(msRaw.expiresAt).substring(0, 10) : "",
            status: msRaw.status || "active",
            enabled: msRaw.enabled !== undefined ? msRaw.enabled === true : !!msRaw.name
        };
        root.editForm = ms;
        for (var j = 0; j < root.providers.length; ++j)
            if (root.providers[j].id === providerId) providerCombo.currentIndex = j;
        if (formLoader.item) formLoader.item.reloadFromForm();
    }

    function saveForm() {
        if (root.editProviderId === "") return;
        var f = root.editForm;
        var ms = {
            name: f.name,
            currency: (f.currency || "USD").toUpperCase(),
            billingPeriod: f.billingPeriod,
            status: f.status,
            enabled: f.enabled,
            renewsAt: f.renewsAt ? (f.renewsAt.length === 10 ? f.renewsAt + "T00:00:00Z" : f.renewsAt) : "",
            expiresAt: f.expiresAt ? (f.expiresAt.length === 10 ? f.expiresAt + "T00:00:00Z" : f.expiresAt) : ""
        };
        if (f.price !== "" && !isNaN(Number(f.price)))
            ms.price = Number(f.price);
        root.updateProvider(root.editProviderId, { manualSubscription: ms });
    }

        ScrollView {
            id: subsScroll
                    focus: visible
            activeFocusOnTab: true
            Keys.onPressed: function(event) {
                if (H.handleScrollKeys(event, subsScroll.contentItem)) event.accepted = true
            }
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        contentHeight: subsContent.height
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ScrollBar.vertical.policy: contentHeight > height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded

        Item {
            id: subsContent
            width: subsScroll.availableWidth
            height: innerPaddedCol.implicitHeight + 24
            ColumnLayout {
                id: innerPaddedCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                anchors.topMargin: 12
                spacing: 10
    
                Label { text: H.t(root.strings, "subscriptionsHeading"); color: root.theme.text; font.bold: true; font.pixelSize: 14 }
    
                Label {
                    visible: (root.subscriptions.entries || []).length === 0
                    text: H.t(root.strings, "noSubscriptions")
                    color: root.theme.muted; font.pixelSize: 11; wrapMode: Text.WordWrap; Layout.fillWidth: true
                }
    
                Repeater {
                    model: root.subscriptions.entries || []
                    delegate: Rectangle {
                        Layout.fillWidth: true
                        color: root.theme.card; radius: 8; border.color: root.theme.border
                        implicitHeight: entryCol.implicitHeight + 16
                        ColumnLayout {
                            id: entryCol
                            anchors.fill: parent; anchors.margins: 8; spacing: 3
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: modelData.subscription.name || modelData.providerName
                                    color: root.theme.text; font.bold: true; font.pixelSize: 13
                                }
                                Rectangle {
                                    radius: 4; color: root.theme.cardAlt; border.color: root.theme.border
                                    implicitWidth: subBadge.implicitWidth + 8; implicitHeight: subBadge.implicitHeight + 3
                                    Label {
                                        id: subBadge
                                        anchors.centerIn: parent
                                        font.pixelSize: 9
                                        color: root.theme.muted
                                        text: H.t(root.strings, "src_" + String(modelData.subscription.source || "unavailable").replace("+", "_"))
                                    }
                                }
                            }
                            Label {
                                visible: !!modelData.subscription.name && modelData.subscription.name !== modelData.providerName
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                text: modelData.providerName
                                color: root.theme.muted; font.pixelSize: 10
                            }
                            Label {
                                visible: modelData.subscription.hasPrice === true
                                text: H.formatMoney(modelData.subscription.price, modelData.subscription.currency)
                                      + " " + (modelData.subscription.billingPeriod === "yearly" ? H.t(root.strings, "perYear") : H.t(root.strings, "perMonth"))
                                      + (modelData.subscription.billingPeriod === "yearly"
                                         ? "  (" + H.formatMoney(modelData.monthlyEquivalent, modelData.subscription.currency) + " " + H.t(root.strings, "perMonth") + ")"
                                         : "")
                                color: root.theme.muted; font.pixelSize: 11
                            }
                            Label {
                                visible: !!modelData.subscription.renewsAt
                                text: H.t(root.strings, "renews") + ": " + H.formatDate(modelData.subscription.renewsAt)
                                      + (modelData.daysUntilRenewal !== null ? " (" + H.t(root.strings, "in") + " " + Math.ceil(modelData.daysUntilRenewal) + " " + H.t(root.strings, "days") + ")" : "")
                                color: root.theme.muted; font.pixelSize: 11
                            }
                            Label {
                                visible: !modelData.subscription.renewsAt
                                text: H.t(root.strings, "renewalUnavailable")
                                color: root.theme.muted; font.pixelSize: 10
                            }
                        }
                    }
                }
    
                // Totals per currency (never summed across currencies without conversion).
                Rectangle {
                    Layout.fillWidth: true
                    visible: (root.subscriptions.totalsByCurrency || []).length > 0
                    color: root.theme.card; radius: 8; border.color: root.theme.border
                    implicitHeight: totCol.implicitHeight + 16
                    ColumnLayout {
                        id: totCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 3
                        Label { text: H.t(root.strings, "totalsPerCurrency"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                        Repeater {
                            model: root.subscriptions.totalsByCurrency || []
                            delegate: Label {
                                text: H.formatMoney(modelData.monthly, modelData.currency) + " " + H.t(root.strings, "perMonth")
                                      + " • " + H.formatMoney(modelData.yearly, modelData.currency) + " " + H.t(root.strings, "perYear")
                                color: root.theme.text; font.pixelSize: 12
                            }
                        }
                        Label {
                            visible: !!root.subscriptions.convertedUSD
                                     && ((root.subscriptions.totalsByCurrency || []).length > 1
                                         || (((root.subscriptions.totalsByCurrency || [])[0] || {}).currency || "USD") !== "USD")
                            text: H.t(root.strings, "convertedTotal") + ": "
                                  + H.formatMoney(root.subscriptions.convertedUSD ? root.subscriptions.convertedUSD.monthly : 0, "USD") + " " + H.t(root.strings, "perMonth")
                                  + " • " + H.formatMoney(root.subscriptions.convertedUSD ? root.subscriptions.convertedUSD.yearly : 0, "USD") + " " + H.t(root.strings, "perYear")
                                  + " (" + H.t(root.strings, "estimate") + ")"
                            color: root.theme.text; font.pixelSize: 11; wrapMode: Text.WordWrap; Layout.fillWidth: true
                        }
                        Label {
                            visible: !root.subscriptions.convertedUSD && !!root.subscriptions.conversionNote
                            text: root.subscriptions.conversionNote || ""
                            color: root.theme.muted; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true
                        }
                    }
                }
    
                // Manual subscription editor.
                Rectangle {
                    Layout.fillWidth: true
                    color: root.theme.card; radius: 8; border.color: root.theme.border
                    implicitHeight: editCol.implicitHeight + 16
                    ColumnLayout {
                        id: editCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 6
                        Label { text: H.t(root.strings, "manualSubscription"); color: root.theme.text; font.bold: true; font.pixelSize: 13 }
                        Label { text: H.t(root.strings, "manualSubscriptionHint"); color: root.theme.muted; font.pixelSize: 10; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                        ComboBox {
                            id: providerCombo
                            Layout.fillWidth: true
                            model: root.providers.map(function (p) { return p.name || p.id; })
                            onActivated: {
                                if (index >= 0 && index < root.providers.length)
                                    root.loadForm(root.providers[index].id);
                            }
                        }
                        Loader {
                            id: formLoader
                            Layout.fillWidth: true
                            sourceComponent: Component {
                                ColumnLayout {
                                    id: formRoot
                                    spacing: 6
                                    width: parent ? parent.width : 0
                                    function reloadFromForm() {
                                        fName.text = root.editForm.name || "";
                                        fPrice.text = root.editForm.price || "";
                                        fCurrency.text = root.editForm.currency || "USD";
                                        fRenews.text = root.editForm.renewsAt || "";
                                        fExpires.text = root.editForm.expiresAt || "";
                                        fEnabled.checked = root.editForm.enabled !== false;
                                        for (var i = 0; i < fPeriod.count; ++i)
                                            if (fPeriod.textAt(i) === root.editForm.billingPeriod) fPeriod.currentIndex = i;
                                    }
                                    GridLayout {
                                        columns: 2; columnSpacing: 8; rowSpacing: 5; Layout.fillWidth: true
                                        Label { text: H.t(root.strings, "name"); color: root.theme.muted; font.pixelSize: 11 }
                                        TextField {
                                            id: fName; Layout.fillWidth: true
                                            placeholderText: "OpenCode Go"
                                            onTextEdited: root.editForm.name = text
                                        }
                                        Label { text: H.t(root.strings, "price"); color: root.theme.muted; font.pixelSize: 11 }
                                        TextField {
                                            id: fPrice; Layout.fillWidth: true
                                            placeholderText: "10.00"
                                            validator: RegularExpressionValidator { regularExpression: /^[0-9]*([.,][0-9]{0,2})?$/ }
                                            onTextEdited: root.editForm.price = text.replace(",", ".")
                                        }
                                        Label { text: H.t(root.strings, "currency"); color: root.theme.muted; font.pixelSize: 11 }
                                        TextField {
                                            id: fCurrency; Layout.fillWidth: true
                                            placeholderText: "USD"
                                            onTextEdited: root.editForm.currency = text.toUpperCase()
                                        }
                                        Label { text: H.t(root.strings, "billingPeriod"); color: root.theme.muted; font.pixelSize: 11 }
                                        ComboBox {
                                            id: fPeriod
                                            Layout.fillWidth: true
                                            model: ["monthly", "yearly"]
                                            onActivated: root.editForm.billingPeriod = currentText
                                        }
                                        Label { text: H.t(root.strings, "renewalDate"); color: root.theme.muted; font.pixelSize: 11 }
                                        TextField {
                                            id: fRenews; Layout.fillWidth: true
                                            placeholderText: "YYYY-MM-DD"
                                            onTextEdited: root.editForm.renewsAt = text
                                        }
                                        Label { text: H.t(root.strings, "expiryDate"); color: root.theme.muted; font.pixelSize: 11 }
                                        TextField {
                                            id: fExpires; Layout.fillWidth: true
                                            placeholderText: "YYYY-MM-DD"
                                            onTextEdited: root.editForm.expiresAt = text
                                        }
                                    }
                                    CheckBox {
                                        id: fEnabled
                                        text: H.t(root.strings, "enabled")
                                        onToggled: root.editForm.enabled = checked
                                    }
                                    RowLayout {
                                        Button {
                                            text: H.t(root.strings, "saveManualSubscription")
                                            enabled: root.editProviderId !== ""
                                            onClicked: root.saveForm()
                                        }
                                        Item { Layout.fillWidth: true }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    onProvidersChanged: {
        if (root.editProviderId === "" && root.providers.length > 0)
            root.loadForm(root.providers[0].id);
    }
    Component.onCompleted: {
        if (root.editProviderId === "" && root.providers.length > 0)
            root.loadForm(root.providers[0].id);
    }
}
