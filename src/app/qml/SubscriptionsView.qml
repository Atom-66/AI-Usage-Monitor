import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "helpers.js" as H
import "subscriptions.js" as Sub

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
    property var editForm: Sub.formFromManual({})
    property var formErrors: ({})
    property string saveStatus: ""
    property bool formDirty: false

    function providerIndex(id) {
        for (var i = 0; i < root.providers.length; ++i)
            if (root.providers[i].id === id) return i;
        return -1;
    }

    function loadForm(providerId) {
        root.editProviderId = providerId;
        var found = null;
        var settingsProviders = (root.settings && root.settings.providers) ? root.settings.providers : [];
        for (var i = 0; i < settingsProviders.length; ++i)
            if (settingsProviders[i].id === providerId) found = settingsProviders[i];
        var msRaw = (found && found.manualSubscription) ? found.manualSubscription : {};
        root.editForm = Sub.formFromManual(msRaw);
        root.formErrors = ({});
        root.saveStatus = "";
        root.formDirty = false;
        providerCombo.currentIndex = root.providerIndex(providerId);
        if (formLoader.item) formLoader.item.reloadFromForm();
    }

    function syncProviderSelection() {
        if (root.providers.length === 0) {
            root.editProviderId = "";
            root.editForm = Sub.formFromManual({});
            root.formErrors = ({});
            root.saveStatus = "";
            root.formDirty = false;
            providerCombo.currentIndex = -1;
            if (formLoader.item) formLoader.item.reloadFromForm();
            return;
        }
        var idx = root.providerIndex(root.editProviderId);
        if (idx < 0) {
            root.loadForm(root.providers[0].id);
            return;
        }
        if (!root.formDirty) {
            // Refresh from the latest settings/snapshot (e.g. settings arrive after the
            // provider list) unless the user is mid-edit.
            root.loadForm(root.editProviderId);
            return;
        }
        providerCombo.currentIndex = idx;
    }

    function fieldError(field) { return (root.formErrors && root.formErrors[field]) || ""; }

    function clearFieldError(field) {
        if (!root.formErrors || !root.formErrors[field]) return;
        var copy = {};
        for (var k in root.formErrors)
            if (k !== field) copy[k] = root.formErrors[k];
        root.formErrors = copy;
    }

    function localizeErrors(errors) {
        var out = {};
        for (var k in errors) out[k] = H.t(root.strings, errors[k]);
        return out;
    }

    function saveForm() {
        if (root.editProviderId === "") return;
        var result = Sub.buildManualSubscription(root.editForm);
        if (!result.ok) {
            root.formErrors = root.localizeErrors(result.errors);
            root.saveStatus = "";
            return;
        }
        root.formErrors = ({});
        var ms = result.value;
        root.editForm = Sub.formFromManual(ms);
        root.formDirty = false;
        root.saveStatus = H.t(root.strings, "manualSubscriptionSaved");
        if (formLoader.item) formLoader.item.reloadFromForm();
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
                            objectName: "providerCombo"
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
                            onLoaded: if (formLoader.item) formLoader.item.reloadFromForm()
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
                                        fPeriod.currentIndex = root.editForm.billingPeriod === "yearly" ? 1 : 0;
                                    }
                                    GridLayout {
                                        columns: 2; columnSpacing: 8; rowSpacing: 4; Layout.fillWidth: true
                                        Label { text: H.t(root.strings, "name"); color: root.theme.muted; font.pixelSize: 11 }
                                        TextField {
                                            id: fName; objectName: "subNameField"; Layout.fillWidth: true
                                            placeholderText: "OpenCode Go"
                                            onTextEdited: { root.editForm.name = text; root.formDirty = true; root.clearFieldError("name"); }
                                        }
                                        Label {
                                            objectName: "subErrName"
                                            visible: root.fieldError("name").length > 0
                                            text: root.fieldError("name")
                                            color: root.theme.red; font.pixelSize: 10; wrapMode: Text.WordWrap
                                            Layout.columnSpan: 2; Layout.fillWidth: true
                                        }
                                        Label { text: H.t(root.strings, "price"); color: root.theme.muted; font.pixelSize: 11 }
                                        TextField {
                                            id: fPrice; objectName: "subPriceField"; Layout.fillWidth: true
                                            placeholderText: "10.00"
                                            validator: RegularExpressionValidator { regularExpression: /^[0-9]*([.,][0-9]{0,2})?$/ }
                                            onTextEdited: { root.editForm.price = text.replace(",", "."); root.formDirty = true; root.clearFieldError("price"); }
                                        }
                                        Label {
                                            objectName: "subErrPrice"
                                            visible: root.fieldError("price").length > 0
                                            text: root.fieldError("price")
                                            color: root.theme.red; font.pixelSize: 10; wrapMode: Text.WordWrap
                                            Layout.columnSpan: 2; Layout.fillWidth: true
                                        }
                                        Label { text: H.t(root.strings, "currency"); color: root.theme.muted; font.pixelSize: 11 }
                                        TextField {
                                            id: fCurrency; objectName: "subCurrencyField"; Layout.fillWidth: true
                                            placeholderText: "USD"
                                            onTextEdited: { root.editForm.currency = text.toUpperCase(); root.formDirty = true; root.clearFieldError("currency"); }
                                        }
                                        Label {
                                            objectName: "subErrCurrency"
                                            visible: root.fieldError("currency").length > 0
                                            text: root.fieldError("currency")
                                            color: root.theme.red; font.pixelSize: 10; wrapMode: Text.WordWrap
                                            Layout.columnSpan: 2; Layout.fillWidth: true
                                        }
                                        Label { text: H.t(root.strings, "billingPeriod"); color: root.theme.muted; font.pixelSize: 11 }
                                        ComboBox {
                                            id: fPeriod
                                            Layout.fillWidth: true
                                            model: ["monthly", "yearly"]
                                            onActivated: { root.editForm.billingPeriod = currentIndex === 1 ? "yearly" : "monthly"; root.formDirty = true; }
                                        }
                                        Label { text: H.t(root.strings, "renewalDate"); color: root.theme.muted; font.pixelSize: 11 }
                                        TextField {
                                            id: fRenews; objectName: "subRenewsField"; Layout.fillWidth: true
                                            placeholderText: "YYYY-MM-DD"
                                            onTextEdited: { root.editForm.renewsAt = text; root.formDirty = true; root.clearFieldError("renewsAt"); }
                                        }
                                        Label {
                                            objectName: "subErrRenews"
                                            visible: root.fieldError("renewsAt").length > 0
                                            text: root.fieldError("renewsAt")
                                            color: root.theme.red; font.pixelSize: 10; wrapMode: Text.WordWrap
                                            Layout.columnSpan: 2; Layout.fillWidth: true
                                        }
                                        Label { text: H.t(root.strings, "expiryDate"); color: root.theme.muted; font.pixelSize: 11 }
                                        TextField {
                                            id: fExpires; objectName: "subExpiresField"; Layout.fillWidth: true
                                            placeholderText: "YYYY-MM-DD"
                                            onTextEdited: { root.editForm.expiresAt = text; root.formDirty = true; root.clearFieldError("expiresAt"); }
                                        }
                                        Label {
                                            objectName: "subErrExpires"
                                            visible: root.fieldError("expiresAt").length > 0
                                            text: root.fieldError("expiresAt")
                                            color: root.theme.red; font.pixelSize: 10; wrapMode: Text.WordWrap
                                            Layout.columnSpan: 2; Layout.fillWidth: true
                                        }
                                    }
                                    CheckBox {
                                        id: fEnabled
                                        text: H.t(root.strings, "enabled")
                                        onToggled: { root.editForm.enabled = checked; root.formDirty = true; }
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Button {
                                            objectName: "subSaveButton"
                                            text: H.t(root.strings, "saveManualSubscription")
                                            enabled: root.editProviderId !== ""
                                            onClicked: root.saveForm()
                                        }
                                        Label {
                                            objectName: "subSaveStatus"
                                            visible: root.saveStatus.length > 0
                                            text: root.saveStatus
                                            color: root.theme.green; font.pixelSize: 10; wrapMode: Text.WordWrap
                                            Layout.fillWidth: true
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

    onProvidersChanged: {
        root.syncProviderSelection();
        // The ComboBox model binding may update after this handler; re-apply the
        // selection once the new model is in place so the combo never shows a stale row.
        Qt.callLater(root.syncProviderSelection);
    }
    onSettingsChanged: {
        if (!root.formDirty) root.syncProviderSelection();
    }
    Component.onCompleted: {
        root.syncProviderSelection();
        Qt.callLater(root.syncProviderSelection);
    }
}
