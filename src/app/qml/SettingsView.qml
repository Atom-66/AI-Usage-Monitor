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
    property var providerTypes: ({})
    property var providersData: []
    property var setupInfo: ({})
    property string installMessage: ""
    property var diagnosticsLoader: function () { return "{}" }

    signal saveSettings(var obj)
    signal addProvider(string type)
    signal removeProvider(string providerId)
    signal setSecret(string providerId, string secret)
    signal clearSecret(string providerId)
    signal testProvider(string providerId)
    signal useExistingAuth(string providerId)
    signal installComponent(string component)
    signal loginProvider(string providerType)
    signal hermesBrowserLogin(string providerId, string baseUrl)
    signal disconnectProvider(string providerId)

    property var draft: ({ providers: [] })
    property string selectedId: ""
    property string statusText: ""
    property string diagText: ""
    property string secretStatus: ""
    property var providerTypeKeys: []
    property var panelLimitIds: []

    function resetDraft() {
        root.draft = JSON.parse(JSON.stringify(root.settings || ({})));
        if (!root.draft.providers) root.draft.providers = [];
        if (root.selectedId === "" && root.draft.providers.length > 0)
            root.selectedId = root.draft.providers[0].id;
        var keys = [];
        for (var k in root.providerTypes) keys.push(k);
        root.providerTypeKeys = keys;
        populateGeneral();
        populateProviderEditor();
    }
    function currentProvider() {
        var arr = root.draft.providers || [];
        for (var i = 0; i < arr.length; ++i)
            if (arr[i].id === root.selectedId) return arr[i];
        return null;
    }
    function snapshotFor(providerId) {
        var arr = root.providersData || [];
        for (var i = 0; i < arr.length; ++i)
            if (arr[i].id === providerId) return arr[i];
        return ({});
    }
    function setupFor(type, providerId) {
        var info = root.setupInfo || {};
        var perProv = (info.providers || {})[providerId];
        if (perProv) return perProv;
        return info[type] || ({});
    }
    function populateGeneral() {
        var d = root.draft;
        langCombo.currentIndex = (d.language === "pl") ? 1 : 0;
        var ti = 0;
        if (d.theme === "dark") ti = 2; else if (d.theme === "light") ti = 1;
        themeCombo.currentIndex = ti;
        refreshField.text = String(d.refreshSeconds || 300);
        retentionField.text = String(d.historyRetentionDays || 90);
        warnField.text = String(d.warnThreshold || 60);
        highField.text = String(d.highThreshold || 80);
        critField.text = String(d.criticalThreshold || 95);
        showRemainingCheck.checked = d.showRemaining === true;
        showPanelPercentCheck.checked = d.showPercentInPanel === true;
        autostartCheck.checked = d.autostart === true;
        notificationsCheck.checked = d.notificationsEnabled !== false;
        var rates = d.exchangeRates || {};
        var parts = [];
        for (var c in rates) parts.push(c + "=" + rates[c]);
        ratesField.text = parts.join(", ");
        var providerNames = [""];
        for (var i = 0; i < root.draft.providers.length; ++i)
            providerNames.push(root.draft.providers[i].name || root.draft.providers[i].id);
        panelProviderCombo.model = providerNames;
        var idx = 0;
        for (var j = 0; j < root.draft.providers.length; ++j)
            if (root.draft.providers[j].id === d.panelProviderId) idx = j + 1;
        panelProviderCombo.currentIndex = idx;
        rebuildPanelLimits();
    }
    function rebuildPanelLimits() {
        var p = root.draft.panelProviderId || "";
        var names = [""];
        var ids = [""];
        var limits = [];
        for (var i = 0; i < root.providersData.length; ++i)
            if (root.providersData[i].id === p) limits = root.providersData[i].limits || [];
        for (var j = 0; j < limits.length; ++j) {
            names.push(H.limitName(limits[j].name, root.strings));
            ids.push(limits[j].id);
        }
        panelLimitCombo.model = names;
        root.panelLimitIds = ids;
        var sel = root.draft.panelLimitId || "";
        var found = 0;
        for (var x = 0; x < ids.length; ++x) if (ids[x] === sel) found = x;
        panelLimitCombo.currentIndex = found;
    }
    function populateProviderEditor() {
        var p = currentProvider();
        if (!p) return;
        provNameField.text = p.name || "";
        provAccountField.text = p.accountLabel || "";
        provEnvField.text = p.envVar || "";
        provRefreshField.text = String(p.refreshSeconds || 0);
        provBudgetField.text = String(p.monthlyBudget || 0);
        provBudgetCurrencyField.text = p.budgetCurrency || "USD";
        provLowBalanceField.text = String(p.lowBalanceThreshold || 0);
        provEnabledCheck.checked = p.enabled !== false;
        provBaseUrlField.text = (p.options && p.options.baseUrl) ? p.options.baseUrl : "";
        var n = p.notifications || {};
        notifEnabledCheck.checked = n.enabled !== false;
        notifThresholdsCheck.checked = n.thresholds !== false;
        notifResetsCheck.checked = n.resets !== false;
        notifRenewalsCheck.checked = n.renewals !== false;
        notifLowBalanceCheck.checked = n.lowBalance !== false;
        notifAuthCheck.checked = n.auth !== false;
        notifWarnField.text = String(n.warnPercent !== undefined ? n.warnPercent : 80);
        notifCritField.text = String(n.criticalPercent !== undefined ? n.criticalPercent : 95);
        notifBudgetField.text = String(n.budgetPercent !== undefined ? n.budgetPercent : 80);
        var ms = p.manualSubscription || {};
        msNameField.text = ms.name || "";
        msPriceField.text = ms.price !== undefined ? String(ms.price) : "";
        msCurrencyField.text = ms.currency || "USD";
        msPeriodCombo.currentIndex = ms.billingPeriod === "yearly" ? 1 : 0;
        msRenewsField.text = ms.renewsAt ? String(ms.renewsAt).substring(0, 10) : "";
        msExpiresField.text = ms.expiresAt ? String(ms.expiresAt).substring(0, 10) : "";
        msStatusField.text = ms.status || "active";
        msEnabledCheck.checked = ms.enabled !== undefined ? ms.enabled === true : (!!ms.name);
        hiddenLimitsLabel.text = (p.hiddenLimits && p.hiddenLimits.length > 0) ? p.hiddenLimits.join(", ") : H.t(root.strings, "none");
        secretStatus = "";
    }
    function mutateProvider(mutator) {
        var p = currentProvider();
        if (!p) return;
        mutator(p);
    }
    function setNotif(field, value) {
        mutateProvider(function (p) {
            if (!p.notifications) p.notifications = {};
            p.notifications[field] = value;
        });
    }
    function doSave() {
        var d = root.draft;
        d.language = langCombo.currentIndex === 1 ? "pl" : "en";
        d.theme = ["system", "light", "dark"][themeCombo.currentIndex] || "system";
        d.refreshSeconds = parseInt(refreshField.text) || 300;
        d.historyRetentionDays = parseInt(retentionField.text) || 90;
        d.warnThreshold = parseInt(warnField.text) || 60;
        d.highThreshold = parseInt(highField.text) || 80;
        d.criticalThreshold = parseInt(critField.text) || 95;
        d.showRemaining = showRemainingCheck.checked;
        d.showPercentInPanel = showPanelPercentCheck.checked;
        d.autostart = autostartCheck.checked;
        d.notificationsEnabled = notificationsCheck.checked;
        var rates = {};
        var parts = (ratesField.text || "").split(",");
        for (var i = 0; i < parts.length; ++i) {
            var kv = parts[i].split("=");
            if (kv.length === 2) {
                var cur = kv[0].trim().toUpperCase();
                var rate = parseFloat(kv[1]);
                if (cur.length === 3 && rate > 0) rates[cur] = rate;
            }
        }
        d.exchangeRates = rates;
        var p = currentProvider();
        if (p) {
            p.name = provNameField.text;
            p.accountLabel = provAccountField.text;
            p.envVar = provEnvField.text;
            p.enabled = provEnabledCheck.checked;
            p.refreshSeconds = parseInt(provRefreshField.text) || 0;
            p.monthlyBudget = parseFloat(provBudgetField.text) || 0;
            p.budgetCurrency = (provBudgetCurrencyField.text || "USD").toUpperCase();
            p.lowBalanceThreshold = parseFloat(provLowBalanceField.text) || 0;
            if (!p.options) p.options = {};
            if (p.type === "hermes")
                p.options.baseUrl = provBaseUrlField.text.trim();
            if (!p.notifications) p.notifications = {};
            p.notifications.enabled = notifEnabledCheck.checked;
            p.notifications.thresholds = notifThresholdsCheck.checked;
            p.notifications.resets = notifResetsCheck.checked;
            p.notifications.renewals = notifRenewalsCheck.checked;
            p.notifications.lowBalance = notifLowBalanceCheck.checked;
            p.notifications.auth = notifAuthCheck.checked;
            p.notifications.warnPercent = parseFloat(notifWarnField.text) || 80;
            p.notifications.criticalPercent = parseFloat(notifCritField.text) || 95;
            p.notifications.budgetPercent = parseFloat(notifBudgetField.text) || 80;
            if (!p.manualSubscription) p.manualSubscription = {};
            p.manualSubscription.name = msNameField.text;
            p.manualSubscription.currency = (msCurrencyField.text || "USD").toUpperCase();
            p.manualSubscription.billingPeriod = msPeriodCombo.currentIndex === 1 ? "yearly" : "monthly";
            p.manualSubscription.renewsAt = msRenewsField.text ? (msRenewsField.text.length === 10 ? msRenewsField.text + "T00:00:00Z" : msRenewsField.text) : "";
            p.manualSubscription.expiresAt = msExpiresField.text ? (msExpiresField.text.length === 10 ? msExpiresField.text + "T00:00:00Z" : msExpiresField.text) : "";
            p.manualSubscription.status = msStatusField.text || "active";
            p.manualSubscription.enabled = msEnabledCheck.checked;
            if (msPriceField.text !== "" && !isNaN(Number(msPriceField.text)))
                p.manualSubscription.price = Number(msPriceField.text);
            else
                delete p.manualSubscription.price;
        }
        root.saveSettings(root.draft);
        root.statusText = H.t(root.strings, "settingsSaved");
    }
    function reorder(index, delta) {
        var arr = root.draft.providers || [];
        var target = index + delta;
        if (target < 0 || target >= arr.length) return;
        var tmp = arr[index];
        arr[index] = arr[target];
        arr[target] = tmp;
        for (var i = 0; i < arr.length; ++i) arr[i].order = i;
        root.saveSettings(root.draft);
    }
    function addProviderType() {
        var keys = root.providerTypeKeys;
        if (addTypeCombo.currentIndex >= 0 && addTypeCombo.currentIndex < keys.length)
            root.addProvider(keys[addTypeCombo.currentIndex]);
    }
    function triggerTest() {
        if (root.selectedId === "") return;
        root.secretStatus = H.t(root.strings, "testingConnection");
        root.testProvider(root.selectedId);
    }

    onSettingsChanged: resetDraft()
    Component.onCompleted: resetDraft()

    ScrollView {
            id: settingsScroll
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        Item {
            width: settingsScroll.availableWidth
            height: innerPaddedCol.implicitHeight + 12 + 24
            ColumnLayout {
                id: innerPaddedCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                anchors.topMargin: 12
                spacing: 10

                // ---------------------------------------------------------- Providers list
                Rectangle {
                    Layout.fillWidth: true
                    color: root.theme.card; radius: 8; border.color: root.theme.border
                    implicitHeight: provListCol.implicitHeight + 16
                    ColumnLayout {
                        id: provListCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        Label { text: H.t(root.strings, "accountAndIntegrations"); color: root.theme.text; font.bold: true; font.pixelSize: 13 }
                        ScrollView {
                            id: provScroll
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.min(190, provListInner.implicitHeight)
                            clip: true
                            contentWidth: availableWidth
                            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                            ColumnLayout {
                                id: provListInner
                                width: provScroll.availableWidth
                                spacing: 4
                        Repeater {
                            model: root.draft.providers || []
                            delegate: Rectangle {
                                Layout.fillWidth: true
                                color: (modelData.id === root.selectedId) ? root.theme.cardAlt : "transparent"
                                border.color: (modelData.id === root.selectedId) ? root.theme.accent : root.theme.border
                                border.width: 1; radius: 6
                                implicitHeight: rowProv.implicitHeight + 4
                                RowLayout {
                                    id: rowProv
                                    anchors.fill: parent; anchors.margins: 2; spacing: 3
                                    Rectangle {
                                        width: 18; height: 18; radius: 5
                                        color: H.providerColor(modelData.type, root.theme)
                                        Label {
                                            anchors.centerIn: parent
                                            text: H.providerInitial(modelData)
                                            color: "#ffffff"; font.bold: true; font.pixelSize: 10
                                        }
                                    }
                                    Label {
                                        text: (modelData.enabled ? "● " : "○ ") + (modelData.name || modelData.id)
                                        color: modelData.enabled ? root.theme.text : root.theme.muted
                                        font.pixelSize: 10; Layout.fillWidth: true; elide: Text.ElideRight
                                    }
                                    Button {
                                        text: "↑"; flat: true; implicitWidth: 18; implicitHeight: 18; font.pixelSize: 10
                                        enabled: index > 0
                                        onClicked: root.reorder(index, -1)
                                    }
                                    Button {
                                        text: "↓"; flat: true; implicitWidth: 18; implicitHeight: 18; font.pixelSize: 10
                                        enabled: index < (root.draft.providers || []).length - 1
                                        onClicked: root.reorder(index, 1)
                                    }
                                    Button {
                                        text: H.t(root.strings, "edit")
                                        flat: true; implicitHeight: 18; font.pixelSize: 9
                                        onClicked: {
                                            root.selectedId = modelData.id;
                                            root.populateProviderEditor();
                                        }
                                    }
                                }
                            }
                        }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 6
                            ComboBox {
                                id: addTypeCombo; Layout.fillWidth: true
                                model: root.providerTypeKeys.map(function (k) { return root.providerTypes[k].name || k; })
                            }
                            Button {
                                text: "+ " + H.t(root.strings, "addProviderButton")
                                onClicked: root.addProviderType()
                            }
                        }
                    }
                }

                // ---------------------------------------------------------- Selected provider editor
                Rectangle {
                    Layout.fillWidth: true
                    visible: root.currentProvider() !== null
                    color: root.theme.card; radius: 8; border.color: root.theme.border
                    implicitHeight: editProvCol.implicitHeight + 16
                    ColumnLayout {
                        id: editProvCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 6
                        Label {
                            text: H.t(root.strings, "editProvider") + ": " + (root.currentProvider() ? (root.currentProvider().name || root.currentProvider().id) : "")
                            color: root.theme.text; font.bold: true; font.pixelSize: 13
                        }

                        // Status + detection summary
                        Rectangle {
                            Layout.fillWidth: true
                            color: root.theme.cardAlt; radius: 6; border.color: root.theme.border
                            implicitHeight: statCol.implicitHeight + 14
                            ColumnLayout {
                                id: statCol
                                anchors.fill: parent; anchors.margins: 7; spacing: 4
                                Label { text: H.t(root.strings, "providerStatus"); color: root.theme.muted; font.pixelSize: 10; font.bold: true }
                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                                    text: {
                                        var s = root.snapshotFor(root.selectedId);
                                        if (!s || !s.id) return H.t(root.strings, "wizardSummaryUnknown");
                                        return H.shortStatusText(s, root.strings);
                                    }
                                    color: {
                                        var s = root.snapshotFor(root.selectedId);
                                        return H.statusColor(s && s.id ? s : {}, root.theme);
                                    }
                                    font.pixelSize: 12; font.bold: true
                                }
                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                                    text: H.t(root.strings, "authMethod") + ": "
                                          + H.providerAuthHint(root.currentProvider() ? root.currentProvider().type : "", root.providerTypes)
                                    color: root.theme.muted; font.pixelSize: 10
                                }
                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                                    visible: !!(root.snapshotFor(root.selectedId).error || "").length
                                    text: H.t(root.strings, "technicalDetails") + ": " + (root.snapshotFor(root.selectedId).error || "")
                                    color: root.theme.orange; font.pixelSize: 10
                                }
                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                                    visible: root.installMessage.length > 0
                                    text: root.installMessage
                                    color: root.theme.muted; font.pixelSize: 10
                                }
                            }
                        }

                        // Component / existing auth actions
                        Flow {
                            Layout.fillWidth: true; spacing: 6; visible: root.currentProvider() !== null
                            Button {
                                visible: root.currentProvider() !== null && root.currentProvider().type === "antigravity"
                                         && root.setupFor(root.currentProvider().type, root.currentProvider().id).cliFound === false
                                text: H.t(root.strings, "installComponent")
                                onClicked: root.installComponent("antigravity-cli")
                            }
                            Button {
                                visible: root.currentProvider() !== null && root.currentProvider().type === "antigravity"
                                         && root.setupFor(root.currentProvider().type, root.currentProvider().id).cliFound === true
                                text: H.t(root.strings, "reauthorize")
                                onClicked: root.loginProvider("antigravity")
                            }
                            Button {
                                visible: root.currentProvider() !== null && root.currentProvider().type === "codex"
                                text: H.t(root.strings, "reauthorize")
                                onClicked: root.loginProvider("codex")
                            }
                            Button {
                                visible: root.currentProvider() !== null && root.currentProvider().type === "opencode-go"
                                         && root.setupFor(root.currentProvider().type, root.currentProvider().id).existingAuth === true
                                text: H.t(root.strings, "useExistingAuth")
                                onClicked: root.useExistingAuth(root.selectedId)
                            }
                            Button {
                                visible: root.currentProvider() !== null && root.currentProvider().type === "hermes"
                                text: H.t(root.strings, "hermesBrowserLogin")
                                onClicked: root.hermesBrowserLogin(root.selectedId, provBaseUrlField.text)
                            }
                        }
                        Label {
                            Layout.fillWidth: true; wrapMode: Text.WordWrap
                            visible: root.currentProvider() !== null && (
                                (root.currentProvider().type === "antigravity"
                                 && root.setupFor(root.currentProvider().type, root.currentProvider().id).cliFound !== undefined)
                                || (root.currentProvider().type === "codex"
                                 && root.setupFor(root.currentProvider().type, root.currentProvider().id).authFound === true)
                                || (root.currentProvider().type === "claude-code"
                                 && root.setupFor(root.currentProvider().type, root.currentProvider().id).authFound === true)
                                || (root.currentProvider().type === "opencode-go"
                                 && root.setupFor(root.currentProvider().type, root.currentProvider().id).existingAuth === true))
                            text: {
                                var p = root.currentProvider(); if (!p) return "";
                                var det = root.setupFor(p.type, p.id);
                                if (p.type === "antigravity" && det.cliFound === false) return H.t(root.strings, "componentMissingHint") + " " + H.t(root.strings, "authAntigravityInstallNote");
                                if (p.type === "antigravity" && det.cliFound === true) return H.t(root.strings, "authAntigravityExisting") + ". " + H.t(root.strings, "authAntigravityLoginNote");
                                if (p.type === "codex" && det.authFound) return H.t(root.strings, "existingAuthDetected") + " — " + H.t(root.strings, "authCodexExisting");
                                if (p.type === "claude-code" && det.authFound) return H.t(root.strings, "existingAuthDetected") + " — " + H.t(root.strings, "authClaudeExisting");
                                if (p.type === "opencode-go" && det.existingAuth) return H.t(root.strings, "wizardUseExistingHint");
                                return "";
                            }
                            color: root.theme.muted; font.pixelSize: 10
                        }

                        // Basic provider fields
                        GridLayout {
                            columns: 2; columnSpacing: 8; rowSpacing: 5; Layout.fillWidth: true
                            Label { text: H.t(root.strings, "name"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: provNameField; Layout.fillWidth: true }
                            Label { text: H.t(root.strings, "accountLabel"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: provAccountField; Layout.fillWidth: true }
                            Label { text: H.t(root.strings, "envVar"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: provEnvField; Layout.fillWidth: true; placeholderText: "OPENCODE_GO_API_KEY" }
                            Label {
                                visible: root.currentProvider() !== null && root.currentProvider().type === "hermes"
                                text: H.t(root.strings, "serverUrl"); color: root.theme.muted; font.pixelSize: 11
                            }
                            TextField {
                                id: provBaseUrlField; Layout.fillWidth: true
                                visible: root.currentProvider() !== null && root.currentProvider().type === "hermes"
                                placeholderText: "https://hermes.example.com"
                            }
                            Label { text: H.t(root.strings, "refreshOverride"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: provRefreshField; Layout.fillWidth: true; validator: IntValidator { bottom: 0; top: 86400 } }
                            Label { text: H.t(root.strings, "monthlyBudget"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: provBudgetField; Layout.fillWidth: true }
                            Label { text: H.t(root.strings, "currency"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: provBudgetCurrencyField; Layout.fillWidth: true; placeholderText: "USD" }
                            Label { text: H.t(root.strings, "lowBalanceThreshold"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: provLowBalanceField; Layout.fillWidth: true }
                        }
                        CheckBox { id: provEnabledCheck; text: H.t(root.strings, "enabled") }

                        // Secret and connection controls
                        ColumnLayout {
                            Layout.fillWidth: true; spacing: 4
                            TextField {
                                id: secretField; Layout.fillWidth: true
                                echoMode: TextInput.Password
                                placeholderText: H.t(root.strings, "apiKeyPlaceholder")
                            }
                            Flow {
                            Layout.fillWidth: true; spacing: 6
                            Button {
                                text: H.t(root.strings, "saveKey")
                                onClicked: {
                                    if (secretField.text.length === 0) {
                                        root.secretStatus = H.t(root.strings, "enterKey");
                                    } else {
                                        var res = root.setSecret(root.selectedId, secretField.text);
                                        secretField.text = "";
                                        root.secretStatus = (res === "OK" || res === "stored") ? H.t(root.strings, "keyStored") : String(res);
                                    }
                                }
                            }
                            Button {
                                text: H.t(root.strings, "clearKey")
                                flat: true
                                onClicked: {
                                    root.clearSecret(root.selectedId);
                                    root.secretStatus = H.t(root.strings, "keyCleared");
                                }
                            }
                            }
                        }
                        Label {
                            text: H.t(root.strings, "keyStorageNote")
                            color: root.theme.muted; font.pixelSize: 10
                            wrapMode: Text.WordWrap; Layout.fillWidth: true
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 6
                            Button {
                                text: H.t(root.strings, "testConnection")
                                highlighted: true
                                onClicked: root.triggerTest()
                            }
                            Button {
                                text: H.t(root.strings, "addAnotherAccount")
                                flat: true
                                onClicked: {
                                    var p = root.currentProvider();
                                    if (p) root.addProvider(p.type);
                                }
                            }
                            Button {
                                text: H.t(root.strings, "disconnect")
                                flat: true
                                onClicked: {
                                    root.disconnectProvider(root.selectedId);
                                    root.secretStatus = H.t(root.strings, "keyCleared");
                                }
                            }
                            Button {
                                text: H.t(root.strings, "removeProvider")
                                flat: true
                                onClicked: root.removeProvider(root.selectedId)
                            }
                        }
                        Label {
                            text: root.secretStatus
                            color: root.theme.muted; font.pixelSize: 10
                            wrapMode: Text.WordWrap; Layout.fillWidth: true
                        }
                        Label {
                            text: H.t(root.strings, "disconnectHint")
                            color: root.theme.muted; font.pixelSize: 9
                            wrapMode: Text.WordWrap; Layout.fillWidth: true
                        }

                        // Manual subscription
                        Label { text: H.t(root.strings, "manualSubscription"); color: root.theme.text; font.bold: true; font.pixelSize: 12; Layout.topMargin: 2 }
                        GridLayout {
                            columns: 2; columnSpacing: 8; rowSpacing: 5; Layout.fillWidth: true
                            Label { text: H.t(root.strings, "name"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: msNameField; Layout.fillWidth: true; placeholderText: H.t(root.strings, "subscriptionName") }
                            Label { text: H.t(root.strings, "price"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: msPriceField; Layout.fillWidth: true; placeholderText: "10.00" }
                            Label { text: H.t(root.strings, "currency"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: msCurrencyField; Layout.fillWidth: true; placeholderText: "USD" }
                            Label { text: H.t(root.strings, "billingPeriod"); color: root.theme.muted; font.pixelSize: 11 }
                            ComboBox { id: msPeriodCombo; Layout.fillWidth: true; model: ["monthly", "yearly"] }
                            Label { text: H.t(root.strings, "renewalDate"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: msRenewsField; Layout.fillWidth: true; placeholderText: "YYYY-MM-DD" }
                            Label { text: H.t(root.strings, "expiryDate"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: msExpiresField; Layout.fillWidth: true; placeholderText: "YYYY-MM-DD" }
                            Label { text: H.t(root.strings, "status"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: msStatusField; Layout.fillWidth: true; placeholderText: "active" }
                        }
                        CheckBox { id: msEnabledCheck; text: H.t(root.strings, "manualSubscriptionEnabled") }

                        // Per-provider notifications
                        Label { text: H.t(root.strings, "providerNotifications"); color: root.theme.text; font.bold: true; font.pixelSize: 12; Layout.topMargin: 2 }
                        GridLayout {
                            columns: 2; columnSpacing: 8; rowSpacing: 0; Layout.fillWidth: true
                            CheckBox { id: notifEnabledCheck; text: H.t(root.strings, "enableNotifications"); onToggled: root.setNotif("enabled", checked) }
                            CheckBox { id: notifThresholdsCheck; text: H.t(root.strings, "notifyThresholds"); onToggled: root.setNotif("thresholds", checked) }
                            CheckBox { id: notifResetsCheck; text: H.t(root.strings, "notifyResets"); onToggled: root.setNotif("resets", checked) }
                            CheckBox { id: notifRenewalsCheck; text: H.t(root.strings, "notifyRenewals"); onToggled: root.setNotif("renewals", checked) }
                            CheckBox { id: notifLowBalanceCheck; text: H.t(root.strings, "notifyLowBalance"); onToggled: root.setNotif("lowBalance", checked) }
                            CheckBox { id: notifAuthCheck; text: H.t(root.strings, "notifyAuth"); onToggled: root.setNotif("auth", checked) }
                        }
                        GridLayout {
                            columns: 2; columnSpacing: 8; rowSpacing: 5; Layout.fillWidth: true
                            Label { text: H.t(root.strings, "notifyWarnPercent"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: notifWarnField; Layout.fillWidth: true }
                            Label { text: H.t(root.strings, "notifyCritPercent"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: notifCritField; Layout.fillWidth: true }
                            Label { text: H.t(root.strings, "notifyBudgetPercent"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: notifBudgetField; Layout.fillWidth: true }
                        }

                        RowLayout {
                            Layout.fillWidth: true; spacing: 6
                            Label { text: H.t(root.strings, "hiddenLimits") + ":"; color: root.theme.muted; font.pixelSize: 11 }
                            Label { id: hiddenLimitsLabel; Layout.fillWidth: true; color: root.theme.text; font.pixelSize: 11; elide: Text.ElideRight }
                            Button {
                                text: H.t(root.strings, "clearHidden")
                                flat: true; font.pixelSize: 10
                                onClicked: {
                                    root.mutateProvider(function (p) { p.hiddenLimits = []; });
                                    hiddenLimitsLabel.text = H.t(root.strings, "none");
                                }
                            }
                        }
                    }
                }

                // ---------------------------------------------------------- General
                Rectangle {
                    Layout.fillWidth: true
                    color: root.theme.card; radius: 8; border.color: root.theme.border
                    implicitHeight: genCol.implicitHeight + 16
                    ColumnLayout {
                        id: genCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 6
                        Label { text: H.t(root.strings, "general"); color: root.theme.text; font.bold: true; font.pixelSize: 13 }
                        GridLayout {
                            columns: 2; columnSpacing: 8; rowSpacing: 5; Layout.fillWidth: true
                            Label { text: H.t(root.strings, "language"); color: root.theme.muted; font.pixelSize: 11 }
                            ComboBox { id: langCombo; Layout.fillWidth: true; model: ["English", "Polski"] }
                            Label { text: H.t(root.strings, "theme"); color: root.theme.muted; font.pixelSize: 11 }
                            ComboBox { id: themeCombo; Layout.fillWidth: true; model: [H.t(root.strings, "themeSystem"), H.t(root.strings, "themeLight"), H.t(root.strings, "themeDark")] }
                            Label { text: H.t(root.strings, "refreshSeconds"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: refreshField; Layout.fillWidth: true; validator: IntValidator { bottom: 30; top: 86400 } }
                            Label { text: H.t(root.strings, "retentionDays"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: retentionField; Layout.fillWidth: true; validator: IntValidator { bottom: 1; top: 3650 } }
                            Label { text: H.t(root.strings, "warnThreshold"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: warnField; Layout.fillWidth: true; validator: IntValidator { bottom: 1; top: 95 } }
                            Label { text: H.t(root.strings, "highThreshold"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: highField; Layout.fillWidth: true; validator: IntValidator { bottom: 1; top: 99 } }
                            Label { text: H.t(root.strings, "criticalThreshold"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: critField; Layout.fillWidth: true; validator: IntValidator { bottom: 1; top: 100 } }
                            Label { text: H.t(root.strings, "panelProvider"); color: root.theme.muted; font.pixelSize: 11 }
                            ComboBox {
                                id: panelProviderCombo; Layout.fillWidth: true
                                onActivated: {
                                    root.draft.panelProviderId = currentIndex > 0 ? root.draft.providers[currentIndex - 1].id : "";
                                    root.draft.panelLimitId = "";
                                    root.rebuildPanelLimits();
                                }
                            }
                            Label { text: H.t(root.strings, "panelLimit"); color: root.theme.muted; font.pixelSize: 11 }
                            ComboBox {
                                id: panelLimitCombo; Layout.fillWidth: true
                                onActivated: {
                                    var ids = root.panelLimitIds || [];
                                    root.draft.panelLimitId = (currentIndex >= 0 && currentIndex < ids.length) ? ids[currentIndex] : "";
                                }
                            }
                            Label { text: H.t(root.strings, "exchangeRates"); color: root.theme.muted; font.pixelSize: 11 }
                            TextField { id: ratesField; Layout.fillWidth: true; placeholderText: "EUR=1.08, GBP=1.27" }
                        }
                        CheckBox { id: showRemainingCheck; text: H.t(root.strings, "defaultShowRemaining") }
                        CheckBox { id: showPanelPercentCheck; text: H.t(root.strings, "showPercentInPanel") }
                        CheckBox { id: autostartCheck; text: H.t(root.strings, "autostart") }
                        CheckBox { id: notificationsCheck; text: H.t(root.strings, "enableNotifications") }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true; spacing: 8
                    Button {
                        text: H.t(root.strings, "saveSettings")
                        highlighted: true
                        onClicked: root.doSave()
                    }
                    Button {
                        text: H.t(root.strings, "diagnostics")
                        onClicked: { root.diagText = root.diagnosticsLoader(); }
                    }
                    Label {
                        Layout.fillWidth: true
                        text: root.statusText
                        color: root.theme.green
                        font.pixelSize: 11
                        elide: Text.ElideRight
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    visible: root.diagText.length > 0
                    color: root.theme.card; radius: 8; border.color: root.theme.border
                    implicitHeight: diagArea.implicitHeight + 16
                    ScrollView {
                        id: diagScroll
                        anchors.fill: parent
                        anchors.margins: 8
                        clip: true
                        TextArea {
                            id: diagArea
                            readOnly: true
                            text: root.diagText
                            font.family: "monospace"
                            font.pixelSize: 9
                            color: root.theme.text
                            background: null
                            wrapMode: TextArea.WrapAnywhere
                        }
                    }
                }
            }
        }
    }
}
