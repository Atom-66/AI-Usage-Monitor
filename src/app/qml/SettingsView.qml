import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "helpers.js" as H

Rectangle {
    id: root
    function currentScrollItem() {
        if (root.section === 0) return providerEditorScroll.contentItem;
        if (root.section === 1) return generalScroll.contentItem;
        if (root.section === 3) return aboutScroll.contentItem;
        return diagScrollPage.contentItem;
    }
    color: theme.bg
    property var theme
    property var strings
    property string appVersion: ""
    property bool daemonConnected: false
    property string aboutStatus: ""
    property var settings: ({})
    property var providerTypes: ({})
    property var providersData: []
    property var setupInfo: ({})
    property string installMessage: ""
    property bool installing: false
    property string cliLoginMessage: ""
    property bool hermesLoginBusy: false
    property string hermesLoginMessage: ""
    property bool loginBusy: false
    property string loginMessage: ""
    property string loginProviderId: ""
    property int initialSection: 0
    property bool initialAdvanced: false
    property string initialProvider: ""
    property string diagError: ""
    property bool saveBusy: false
    property string pendingSaveTarget: ""

    signal saveSettings(var obj)
    signal addProvider(string type)
    signal removeProvider(string providerId)
    signal setSecret(string providerId, string secret)
    signal clearSecret(string providerId)
    signal testProvider(string providerId)
    signal useExistingAuth(string providerId)
    signal installComponent(string component)
    signal loginProvider(string providerType)
    signal browserLoginRequested(string providerId, string providerType)
    signal cancelLoginRequested()
    signal hermesBrowserLogin(string providerId, string baseUrl)
    signal disconnectProvider(string providerId)

    property var draft: ({ providers: [] })
    property string selectedId: ""
    property var selectedSnapshot: ({})
    property string statusText: ""
    property string diagText: ""
    property string secretStatus: ""
    property string generalStatus: ""
    property bool diagLoading: false
    property bool testing: false
    property int section: 0
    property bool advancedOpen: false
    property bool secretVisible: false
    property var providerTypeKeys: []
    property var panelLimitIds: []
    property int fieldLabelWidth: root.width < 380 ? 88 : (root.width < 520 ? 118 : 140)

    function resetDraft() {
        root.draft = JSON.parse(JSON.stringify(root.settings || {}));
        if (!root.draft.providers) root.draft.providers = [];
        if (root.selectedId === "" || !root.currentProvider()) {
            root.selectedId = root.draft.providers.length > 0 ? root.draft.providers[0].id : "";
        }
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
        return info[type] || ({}); // e.g. codex / claude-code shared CLI detection
    }
    function populateGeneral() {
        var d = root.draft;
        if (!langCombo) return;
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
        if (!panelLimitCombo) return;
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
        root.selectedSnapshot = root.snapshotFor(root.selectedId);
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
        secretField.text = "";
        secretStatus = "";
    }
    function activateSettings(section, advanced, providerId) {
        if (providerId && String(providerId).length > 0) {
            if (root.providerIndex(providerId) >= 0)
                root.openProvider(providerId);
            else if (section >= 0 && section <= 3)
                root.section = section;
        } else {
            if (root.selectedId === "" || !root.currentProvider())
                root.selectedId = root.draft.providers.length > 0 ? root.draft.providers[0].id : "";
            if (section >= 0 && section <= 3)
                root.section = section;
            root.selectedSnapshot = root.snapshotFor(root.selectedId);
            root.populateProviderEditor();
        }
        root.advancedOpen = advanced === true;
    }
    function openProvider(id) {
        if (id === "") return;
        root.section = 0;
        root.selectedId = id;
        root.advancedOpen = false;
        root.populateProviderEditor();
    }
    function selectProvider(id) {
        if (root.selectedId === id) return;
        root.selectedId = id;
        root.advancedOpen = false;
        root.populateProviderEditor();
    }
    function isProblematic(s) {
        if (!s || !s.id) return false;
        return s.authStatus === "unauthorized" || s.authStatus === "expired" || s.authStatus === "missing_key"
            || s.connection === "error" || s.connection === "offline" || s.connection === "not_configured";
    }
    function selectedProblematic() { return root.isProblematic(root.selectedSnapshot); }
    function selectedBusy() {
        // Browser sign-in is long-running and cancellable; it must not disable saving/testing
        // an API token for the same provider.
        return root.testing || root.installing || root.hermesLoginBusy;
    }
    function transientMessage() {
        var p = root.currentProvider();
        if (!p) return "";
        if (root.loginBusy && root.loginProviderId === root.selectedId) return root.loginMessage;
        if (root.loginMessage.length > 0 && root.loginProviderId === root.selectedId) return root.loginMessage;
        if (root.secretStatus.length > 0) return root.secretStatus;
        if (root.installMessage.length > 0) return root.installMessage;
        if (root.hermesLoginMessage.length > 0) return root.hermesLoginMessage;
        if (root.cliLoginMessage.length > 0) return root.cliLoginMessage;
        return "";
    }
    function editorMessage() {
        var msg = root.transientMessage();
        if (msg.length > 0) return msg;
        if (root.selectedProblematic()) return H.t(root.strings, "authRemediateHint");
        return "";
    }
    function isOpencodeType(p) { return p && p.type === "opencode-go"; }
    function isCodexType(p) { return p && p.type === "codex"; }
    function providerIndex(id) {
        var arr = root.draft.providers || [];
        for (var i = 0; i < arr.length; ++i)
            if (arr[i].id === id) return i;
        return -1;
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
    function syncGeneral() {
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
    }
    function syncProvider() {
        var p = currentProvider();
        if (!p) return;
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
    function doSave() {
        syncGeneral();
        syncProvider();
        root.saveBusy = true;
        root.pendingSaveTarget = "provider";
        root.secretStatus = H.t(root.strings, "savingSettings");
        root.saveSettings(root.draft);
    }
    function saveGeneral() {
        syncGeneral();
        root.saveBusy = true;
        root.pendingSaveTarget = "general";
        root.generalStatus = H.t(root.strings, "savingSettings");
        root.saveSettings(root.draft);
    }
    function doSaveAndTest() {
        if (root.loginBusy && root.loginProviderId === root.selectedId)
            root.cancelLoginRequested();
        syncGeneral();
        syncProvider();
        root.saveSettings(root.draft);
        var key = secretField.text.trim();
        if (key.length > 0) {
            root.setSecret(root.selectedId, key);
            secretField.text = "";
        }
        root.statusText = "";
        root.secretStatus = H.t(root.strings, "testingConnection");
        root.testing = true;
        testGuard.restart();
        root.testProvider(root.selectedId);
    }
    function triggerTest() {
        if (root.selectedId === "") return;
        root.secretStatus = H.t(root.strings, "testingConnection");
        root.testing = true;
        testGuard.restart();
        root.testProvider(root.selectedId);
    }
    function clearSelectedKey() {
        // The Main view reports success or the storage error through secretStatus.
        root.secretStatus = H.t(root.strings, "testingConnection");
        root.clearSecret(root.selectedId);
    }
    function disconnectSelected() {
        root.secretStatus = H.t(root.strings, "testingConnection");
        root.disconnectProvider(root.selectedId);
    }
    function removeSelected() {
        var id = root.selectedId;
        if (id === "") return;
        root.selectedId = "";
        root.removeProvider(id);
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
    function moveSelected(delta) {
        var i = providerIndex(root.selectedId);
        if (i >= 0) root.reorder(i, delta);
    }
    function addProviderType() {
        var keys = root.providerTypeKeys;
        if (addTypeCombo.currentIndex >= 0 && addTypeCombo.currentIndex < keys.length)
            root.addProvider(keys[addTypeCombo.currentIndex]);
    }
    function runDiagnostics() {
        if (root.diagLoading) return;
        root.diagLoading = true;
        root.diagError = "";
        controller.diagnostics();
    }

    Connections {
        target: controller
        function onDiagnosticsReady(json, error) {
            root.diagLoading = false;
            if (error && error.length > 0) {
                root.diagError = H.t(root.strings, "diagnosticsLoadFailed") + error;
                return;
            }
            root.diagError = "";
            root.diagText = String(json || "{}");
        }
        function onSettingsSaveFinished(success, message) {
            root.saveBusy = false;
            var text = success ? H.t(root.strings, "settingsSaved") : message;
            if (root.pendingSaveTarget === "general")
                root.generalStatus = text;
            else if (root.pendingSaveTarget === "provider")
                root.secretStatus = text;
            root.pendingSaveTarget = "";
        }
    }
    function providerIssues() {
        var out = [];
        var arr = root.providersData || [];
        for (var i = 0; i < arr.length; ++i) {
            var s = arr[i];
            if (!s || !s.id) continue;
            var bad = (s.error || "").length > 0 || s.connection === "error" || s.connection === "offline"
                      || s.authStatus === "unauthorized" || s.authStatus === "expired";
            if (!bad) continue;
            var detail = String(s.error || "").replace(/:\s*$/, "").trim();
            if (detail.length === 0) detail = H.shortStatusText(s, root.strings);
            out.push({ id: s.id, name: s.name || s.id, detail: detail, color: root.statusColorOf(s.id) });
        }
        return out;
    }
    function statusOf(providerId) {
        var s = root.snapshotFor(providerId);
        if (!s || !s.id) return "";
        return H.shortStatusText(s, root.strings);
    }
    function statusColorOf(providerId) {
        var s = root.snapshotFor(providerId);
        if (!s || !s.id) return root.theme.muted;
        var k = H.shortStatusKey(s);
        if (k === "statusConfigurationRequired") return root.theme.orange;
        return H.statusColor(s, root.theme);
    }
    function providerDet() {
        var p = root.currentProvider();
        if (!p) return ({});
        return root.setupFor(p.type, p.id);
    }
    function setupSummary() {
        var p = root.currentProvider();
        if (!p) return "";
        var det = root.setupFor(p.type, p.id);
        if (p.type === "opencode-go" && det.existingAuth === true) return H.t(root.strings, "wizardUseExistingHint");
        if (p.type === "antigravity") {
            if (det.cliFound === false) return H.t(root.strings, "componentMissingHint");
            if (det.cliFound === true) return H.t(root.strings, "authAntigravityExisting");
        }
        if (p.type === "codex" && det.authFound === true) return H.t(root.strings, "authCodexExisting");
        if (p.type === "claude-code" && det.authFound === true) return H.t(root.strings, "authClaudeExisting");
        if (p.type === "hermes") return H.t(root.strings, "remoteHermesHint");
        return "";
    }

    onSettingsChanged: resetDraft()
    onProvidersDataChanged: {
        root.selectedSnapshot = root.snapshotFor(root.selectedId);
        root.testing = false;
    }
    onSectionChanged: {
        if (root.section === 2 && root.diagText.length === 0)
            root.runDiagnostics();
        else if (root.section === 1)
            root.populateGeneral();
    }
    function aboutInfoText() {
        var status = root.daemonConnected ? H.t(root.strings, "daemonConnected") : H.t(root.strings, "standaloneMode");
        return "AI Usage Monitor " + root.appVersion + "\n"
            + H.t(root.strings, "settingsTabAbout") + ": " + H.t(root.strings, "aboutConnection") + " — " + status + "\n"
            + "https://aiusage.atomcode.pl\n"
            + "https://github.com/Atom-66/AI-Usage-Monitor";
    }
    function copyAboutInfo() {
        clipboardHelper.text = root.aboutInfoText();
        clipboardHelper.selectAll();
        clipboardHelper.copy();
        root.aboutStatus = H.t(root.strings, "aboutCopied");
        aboutStatusTimer.restart();
    }
    Timer { id: testGuard; interval: 15000; onTriggered: root.testing = false }
    Timer { id: aboutStatusTimer; interval: 2500; onTriggered: root.aboutStatus = "" }
    TextEdit { id: clipboardHelper; visible: false; width: 1; height: 1 }
    Component.onCompleted: {
        if (root.initialProvider !== "" && root.providerIndex(root.initialProvider) >= 0)
            root.selectedId = root.initialProvider;
        root.resetDraft();
        if (root.initialSection > 0)
            root.section = root.initialSection;
        if (root.initialAdvanced)
            root.advancedOpen = true;
    }

    component SecondaryButton: Button {
        id: secondaryBtn
        implicitHeight: 30
        font.pixelSize: 11
        background: Rectangle {
            radius: 5
            color: secondaryBtn.hovered ? root.theme.cardAlt : root.theme.bg
            border.color: root.theme.border
            border.width: 1
        }
        contentItem: Text {
            text: secondaryBtn.text
            color: secondaryBtn.enabled ? root.theme.text : root.theme.muted
            font.pixelSize: 11
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }

    component AccentButton: Button {
        id: accentBtn
        implicitHeight: 30
        font.pixelSize: 11
        background: Rectangle {
            radius: 5
            color: !accentBtn.enabled ? root.theme.border : (accentBtn.hovered ? Qt.darker(root.theme.accent, 1.1) : root.theme.accent)
        }
        contentItem: Text {
            text: accentBtn.text
            color: "#ffffff"
            font.pixelSize: 11
            font.bold: true
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }

    component AppCombo: ComboBox {
        id: combo
        implicitHeight: 30
        background: Rectangle {
            color: root.theme.bg
            border.color: root.theme.border
            border.width: 1
            radius: 5
        }
        contentItem: Label {
            leftPadding: 8
            rightPadding: 4
            text: combo.displayText
            color: root.theme.text
            font.pixelSize: 11
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }

    component SubTabButton: TabButton {
        id: subTab
        background: Rectangle {
            color: subTab.checked ? root.theme.card : "transparent"
            border.color: subTab.checked ? root.theme.accent : "transparent"
            border.width: 1
            radius: 5
        }
        contentItem: Text {
            text: subTab.text
            color: subTab.checked ? root.theme.text : root.theme.muted
            font.bold: subTab.checked
            font.pixelSize: 11
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }

    // Inline responsive form row: side-by-side on normal widths, stacked label above fields on very narrow windows.
    component FormRow: GridLayout {
        property alias label: lbl.text
        default property alias fields: slot.data
        Layout.fillWidth: true
        columns: root.width < 380 ? 1 : 2
        columnSpacing: 8
        rowSpacing: 4
        Label {
            id: lbl
            Layout.fillWidth: root.width < 380
            Layout.preferredWidth: root.width < 380 ? -1 : root.fieldLabelWidth
            Layout.maximumWidth: root.width < 380 ? 16777215 : root.fieldLabelWidth
            color: root.theme.muted
            font.pixelSize: 11
            wrapMode: Text.WordWrap
            Layout.alignment: root.width < 380 ? Qt.AlignLeft : Qt.AlignVCenter
        }
        RowLayout {
            id: slot
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            spacing: 6
        }
    }

    component SectionCard: Rectangle {
        Layout.fillWidth: true
        color: root.theme.card
        radius: 8
        border.color: root.theme.border
        border.width: 1
        implicitHeight: cardCol.implicitHeight + 20
        default property alias content: cardCol.data
        ColumnLayout {
            id: cardCol
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 10
            spacing: 7
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            color: root.theme.cardAlt
            implicitHeight: 40
            TabBar {
                id: settingsTabs
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                anchors.topMargin: 4
                anchors.bottomMargin: 4
                spacing: 4
                background: null
                currentIndex: root.section
                onCurrentIndexChanged: root.section = currentIndex
                SubTabButton { text: H.t(root.strings, "settingsTabIntegrations") }
                SubTabButton { text: H.t(root.strings, "settingsTabGeneral") }
                SubTabButton { text: H.t(root.strings, "settingsTabDiagnostics") }
                SubTabButton { text: H.t(root.strings, "settingsTabAbout") }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: root.theme.border
        }

        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: root.section

            // ============================================================ Integrations
            ColumnLayout {
                spacing: 8

                SectionCard {
                    Layout.fillWidth: true
                    Layout.leftMargin: 12
                    Layout.rightMargin: 12
                    Layout.topMargin: 8
                    ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                RowLayout {
                                    Layout.fillWidth: true
                                    Label {
                                        text: H.t(root.strings, "accountAndIntegrations")
                                        color: root.theme.text
                                        font.bold: true
                                        font.pixelSize: 13
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                    }
                                }
                                ListView {
                                    id: provList
                                    Layout.fillWidth: true
                                    visible: (root.draft.providers || []).length > 0
                                    Layout.preferredHeight: visible
                                        ? Math.max(32, Math.min(4, (root.draft.providers || []).length,
                                                              root.height < 600 ? 2 : (root.height < 700 ? 3 : 4)) * 35 - 3) : 0
                                    clip: true
                                    interactive: contentHeight > height
                                    boundsBehavior: Flickable.StopAtBounds
                                    model: root.draft.providers || []
                                    spacing: 3
                                    ScrollBar.vertical: ScrollBar {
                                        policy: provList.contentHeight > provList.height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
                                        width: 5
                                    }
                                    delegate: Rectangle {
                                        id: provDelegate
                                        width: ListView.view.width
                                        height: 32
                                        radius: 6
                                        color: modelData.id === root.selectedId ? root.theme.cardAlt : "transparent"
                                        border.color: modelData.id === root.selectedId ? root.theme.accent : "transparent"
                                        border.width: 1
                                        property var snap: { root.providersData; return root.snapshotFor(modelData.id); }
                                        MouseArea {
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: root.selectProvider(modelData.id)
                                        }
                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 4
                                            anchors.rightMargin: 6
                                            spacing: 8
                                            Rectangle {
                                                width: 22
                                                height: 22
                                                radius: 6
                                                color: H.providerColor(modelData.type, root.theme)
                                                Label {
                                                    anchors.centerIn: parent
                                                    text: H.providerInitial(modelData)
                                                    color: "#ffffff"
                                                    font.bold: true
                                                    font.pixelSize: 10
                                                }
                                            }
                                            Label {
                                                Layout.fillWidth: true
                                                text: modelData.name || modelData.id
                                                color: modelData.enabled === false ? root.theme.muted : root.theme.text
                                                font.pixelSize: 11
                                                elide: Text.ElideRight
                                            }
                                            Label {
                                                visible: text.length > 0
                                                text: root.statusOf(modelData.id)
                                                color: root.statusColorOf(modelData.id)
                                                font.pixelSize: 9
                                                font.bold: true
                                                elide: Text.ElideRight
                                                horizontalAlignment: Text.AlignRight
                                                Layout.preferredWidth: root.width < 380 ? 92 : (root.width < 500 ? 120 : 156)
                                                Layout.maximumWidth: root.width * 0.36
                                            }
                                        }
                                    }
                                }
                                Rectangle {
                                    Layout.fillWidth: true
                                    implicitHeight: 1
                                    color: root.theme.border
                                    opacity: 0.6
                                }
                                FormRow {
                                    label: H.t(root.strings, "addProviderLabel")
                                    AppCombo {
                                        id: addTypeCombo
                                        Layout.fillWidth: true
                                        model: root.providerTypeKeys.map(function (k) { return root.providerTypes[k].name || k; })
                                    }
                                    SecondaryButton {
                                        text: "+ " + H.t(root.strings, "addButton")
                                        onClicked: root.addProviderType()
                                    }
                                }
                            }
                        }

                ScrollView {
                    id: providerEditorScroll
                    focus: visible
                    activeFocusOnTab: true
                    Keys.onPressed: function(event) {
                        if (H.handleScrollKeys(event, providerEditorScroll.contentItem)) event.accepted = true
                    }
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 80
                    Layout.leftMargin: 12
                    Layout.rightMargin: 12
                    Layout.bottomMargin: 8
                    clip: true
                    contentWidth: availableWidth
                    contentHeight: providerEditorContent.height
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    ScrollBar.vertical.policy: contentHeight > height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
                    Item {
                        id: providerEditorContent
                        width: providerEditorScroll.availableWidth
                        height: providerEditorInner.implicitHeight + 12
                        ColumnLayout {
                            id: providerEditorInner
                            y: 2
                            width: parent.width
                            spacing: 8

                            SectionCard {
                                visible: root.currentProvider() !== null
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                // Editor title + enabled toggle
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Rectangle {
                                        width: 30
                                        height: 30
                                        radius: 8
                                        color: root.currentProvider() ? H.providerColor(root.currentProvider().type, root.theme) : root.theme.cardAlt
                                        Label {
                                            anchors.centerIn: parent
                                            text: root.currentProvider() ? H.providerInitial(root.currentProvider()) : ""
                                            color: "#ffffff"
                                            font.bold: true
                                            font.pixelSize: 13
                                        }
                                    }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 0
                                        Label {
                                            Layout.fillWidth: true
                                            text: root.currentProvider() ? (root.currentProvider().name || root.currentProvider().id) : ""
                                            color: root.theme.text
                                            font.bold: true
                                            font.pixelSize: 14
                                            elide: Text.ElideRight
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            visible: text.length > 0
                                            text: root.currentProvider() !== null ? root.statusOf(root.currentProvider().id) : ""
                                            color: root.currentProvider() !== null ? root.statusColorOf(root.currentProvider().id) : root.theme.muted
                                            font.pixelSize: 10
                                            font.bold: true
                                            elide: Text.ElideRight
                                        }
                                    }
                                    CheckBox {
                                        id: provEnabledCheck
                                        text: H.t(root.strings, "enabled")
                                        font.pixelSize: 11
                                    }
                                }

                                // Single inline status/message area (transient messages or one actionable hint; raw errors stay in Diagnostics).
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    visible: root.selectedBusy() || statusLabel.text.length > 0
                                    BusyIndicator {
                                        visible: root.selectedBusy()
                                        running: root.selectedBusy()
                                        Layout.preferredWidth: 16
                                        Layout.preferredHeight: 16
                                        padding: 0
                                    }
                                    Label {
                                        id: statusLabel
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                        text: root.editorMessage()
                                        color: root.transientMessage().length === 0 && root.selectedProblematic()
                                               ? root.theme.orange : root.theme.muted
                                        font.pixelSize: 10
                                    }
                                }

                                // Primary actions
                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 6
                                    AccentButton {
                                        text: H.t(root.strings, "saveAndTest")
                                        enabled: !root.selectedBusy()
                                        onClicked: root.doSaveAndTest()
                                    }
                                    SecondaryButton {
                                        visible: root.currentProvider() !== null
                                                 && (root.currentProvider().type === "opencode-go" || root.currentProvider().type === "codex")
                                        text: root.loginBusy && root.loginProviderId === root.selectedId
                                              ? H.t(root.strings, "browserLoginWaiting")
                                              : (root.selectedProblematic() ? H.t(root.strings, "browserLoginAgain")
                                                                            : H.t(root.strings, "browserLogin"))
                                        enabled: !root.selectedBusy()
                                                 && !(root.loginBusy && root.loginProviderId === root.selectedId)
                                        onClicked: {
                                            root.secretStatus = "";
                                            root.browserLoginRequested(root.selectedId, root.currentProvider().type);
                                        }
                                    }
                                    SecondaryButton {
                                        visible: root.loginBusy && root.loginProviderId === root.selectedId
                                        text: H.t(root.strings, "browserLoginCancel")
                                        onClicked: root.cancelLoginRequested()
                                    }
                                    SecondaryButton {
                                        visible: root.currentProvider() !== null && root.currentProvider().type === "opencode-go"
                                                 && root.providerDet().existingAuth === true
                                        text: H.t(root.strings, "useExistingAuth")
                                        enabled: !root.selectedBusy()
                                        onClicked: {
                                            root.secretStatus = H.t(root.strings, "testingConnection");
                                            root.testing = true;
                                            testGuard.restart();
                                            root.useExistingAuth(root.selectedId);
                                        }
                                    }
                                    Button {
                                        visible: root.currentProvider() !== null && root.currentProvider().type === "antigravity"
                                                 && root.providerDet().cliFound === false
                                        text: root.installing ? H.t(root.strings, "wizardInstalling") : H.t(root.strings, "installComponent")
                                        enabled: !root.selectedBusy()
                                        implicitHeight: 30
                                        onClicked: root.installComponent("antigravity-cli")
                                    }
                                    Button {
                                        visible: root.currentProvider() !== null && root.currentProvider().type === "antigravity"
                                                 && root.providerDet().cliFound === true
                                        text: H.t(root.strings, "reauthorize")
                                        enabled: !root.selectedBusy()
                                        implicitHeight: 30
                                        onClicked: root.loginProvider("antigravity")
                                    }
                                    Button {
                                        visible: root.currentProvider() !== null && root.currentProvider().type === "hermes"
                                        text: root.hermesLoginBusy ? H.t(root.strings, "hermesLoginWaiting") : H.t(root.strings, "hermesBrowserLogin")
                                        enabled: !root.selectedBusy()
                                        implicitHeight: 30
                                        onClicked: root.hermesBrowserLogin(root.selectedId, provBaseUrlField.text)
                                    }
                                    Button {
                                        visible: root.currentProvider() !== null
                                                 && root.selectedSnapshot !== undefined
                                                 && root.selectedSnapshot.authStatus === "missing_key"
                                                 && ["openrouter", "github-copilot", "deepseek", "openai", "anthropic"].indexOf(root.currentProvider().type) >= 0
                                        text: H.t(root.strings, "configureAction")
                                        enabled: !root.selectedBusy()
                                        implicitHeight: 30
                                        onClicked: secretField.forceActiveFocus()
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    visible: root.currentProvider() !== null
                                             && (root.currentProvider().type === "opencode-go" || root.currentProvider().type === "codex")
                                    text: H.t(root.strings, "browserLoginHint")
                                    color: root.theme.muted
                                    font.pixelSize: 9
                                }
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    visible: root.setupSummary().length > 0
                                    text: root.setupSummary()
                                    color: root.theme.muted
                                    font.pixelSize: 10
                                }

                                // Basic account fields
                                FormRow {
                                    label: H.t(root.strings, "name")
                                    TextField {
                                        id: provNameField
                                        Layout.fillWidth: true
                                        implicitHeight: 30
                                    }
                                }
                                FormRow {
                                    label: H.t(root.strings, "accountLabel")
                                    TextField {
                                        id: provAccountField
                                        Layout.fillWidth: true
                                        implicitHeight: 30
                                    }
                                }
                                FormRow {
                                    visible: root.currentProvider() !== null && root.currentProvider().type === "hermes"
                                    label: H.t(root.strings, "serverUrl")
                                    TextField {
                                        id: provBaseUrlField
                                        Layout.fillWidth: true
                                        implicitHeight: 30
                                        placeholderText: "https://hermes.example.com"
                                    }
                                }
                                FormRow {
                                    label: H.t(root.strings, "apiKey")
                                    TextField {
                                        id: secretField
                                        Layout.fillWidth: true
                                        implicitHeight: 30
                                        echoMode: root.secretVisible ? TextInput.Normal : TextInput.Password
                                        placeholderText: H.t(root.strings, "apiKeyEnterPlaceholder")
                                    }
                                    Button {
                                        flat: true
                                        implicitHeight: 30
                                        implicitWidth: 46
                                        Layout.preferredWidth: 46
                                        text: root.secretVisible ? H.t(root.strings, "hide") : H.t(root.strings, "show")
                                        font.pixelSize: 9
                                        padding: 2
                                        onClicked: root.secretVisible = !root.secretVisible
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: H.t(root.strings, "keyStorageShort")
                                    color: root.theme.muted
                                    font.pixelSize: 9
                                }

                                // Advanced disclosure
                                Rectangle {
                                    Layout.fillWidth: true
                                    implicitHeight: 1
                                    color: root.theme.border
                                    opacity: 0.6
                                }
                                Button {
                                    text: root.advancedOpen ? H.t(root.strings, "hideAdvancedOptions")
                                                             : H.t(root.strings, "advancedOptions") + " ▾"
                                    flat: true
                                    font.pixelSize: 11
                                    implicitHeight: 26
                                    onClicked: root.advancedOpen = !root.advancedOpen
                                }

                                Rectangle {
                                    Layout.fillWidth: true
                                    visible: root.advancedOpen
                                    color: root.theme.cardAlt
                                    radius: 6
                                    border.color: root.theme.border
                                    border.width: 1
                                    implicitHeight: advCol.implicitHeight + 18
                                    ColumnLayout {
                                        id: advCol
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        anchors.margins: 9
                                        spacing: 7

                                    Label {
                                        text: H.t(root.strings, "connectionAndRefresh")
                                        color: root.theme.text
                                        font.bold: true
                                        font.pixelSize: 11
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "envVar")
                                        TextField {
                                            id: provEnvField
                                            Layout.fillWidth: true
                                            implicitHeight: 30
                                            placeholderText: "OPENCODE_GO_API_KEY"
                                        }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "refreshOverride")
                                        TextField {
                                            id: provRefreshField
                                            Layout.fillWidth: true
                                            implicitHeight: 30
                                            validator: IntValidator { bottom: 0; top: 86400 }
                                        }
                                    }

                                    Label {
                                        Layout.topMargin: 3
                                        text: H.t(root.strings, "budgetAndAlerts")
                                        color: root.theme.text
                                        font.bold: true
                                        font.pixelSize: 11
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "monthlyBudget")
                                        TextField { id: provBudgetField; Layout.fillWidth: true; implicitHeight: 30 }
                                        TextField { id: provBudgetCurrencyField; Layout.preferredWidth: 62; implicitHeight: 30; placeholderText: "USD" }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "lowBalanceThreshold")
                                        TextField { id: provLowBalanceField; Layout.fillWidth: true; implicitHeight: 30 }
                                    }

                                    Label {
                                        Layout.topMargin: 3
                                        text: H.t(root.strings, "providerNotifications")
                                        color: root.theme.text
                                        font.bold: true
                                        font.pixelSize: 11
                                    }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 1
                                        CheckBox { id: notifEnabledCheck; text: H.t(root.strings, "enableNotifications"); font.pixelSize: 11; onToggled: root.setNotif("enabled", checked) }
                                        CheckBox { id: notifThresholdsCheck; text: H.t(root.strings, "notifyThresholds"); font.pixelSize: 11; onToggled: root.setNotif("thresholds", checked) }
                                        CheckBox { id: notifResetsCheck; text: H.t(root.strings, "notifyResets"); font.pixelSize: 11; onToggled: root.setNotif("resets", checked) }
                                        CheckBox { id: notifRenewalsCheck; text: H.t(root.strings, "notifyRenewals"); font.pixelSize: 11; onToggled: root.setNotif("renewals", checked) }
                                        CheckBox { id: notifLowBalanceCheck; text: H.t(root.strings, "notifyLowBalance"); font.pixelSize: 11; onToggled: root.setNotif("lowBalance", checked) }
                                        CheckBox { id: notifAuthCheck; text: H.t(root.strings, "notifyAuth"); font.pixelSize: 11; onToggled: root.setNotif("auth", checked) }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "notifyWarnPercent")
                                        TextField { id: notifWarnField; Layout.fillWidth: true; implicitHeight: 30 }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "notifyCritPercent")
                                        TextField { id: notifCritField; Layout.fillWidth: true; implicitHeight: 30 }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "notifyBudgetPercent")
                                        TextField { id: notifBudgetField; Layout.fillWidth: true; implicitHeight: 30 }
                                    }

                                    Label {
                                        Layout.topMargin: 3
                                        text: H.t(root.strings, "manualSubscription")
                                        color: root.theme.text
                                        font.bold: true
                                        font.pixelSize: 11
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "subscriptionName")
                                        TextField { id: msNameField; Layout.fillWidth: true; implicitHeight: 30; placeholderText: H.t(root.strings, "subscriptionName") }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "price")
                                        TextField { id: msPriceField; Layout.fillWidth: true; implicitHeight: 30; placeholderText: "10.00" }
                                        TextField { id: msCurrencyField; Layout.preferredWidth: 62; implicitHeight: 30; placeholderText: "USD" }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "billingPeriod")
                                        AppCombo { id: msPeriodCombo; Layout.fillWidth: true; implicitHeight: 30; model: [H.t(root.strings, "monthly"), H.t(root.strings, "yearly")] }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "renewalDate")
                                        TextField { id: msRenewsField; Layout.fillWidth: true; implicitHeight: 30; placeholderText: "YYYY-MM-DD" }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "expiryDate")
                                        TextField { id: msExpiresField; Layout.fillWidth: true; implicitHeight: 30; placeholderText: "YYYY-MM-DD" }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "status")
                                        TextField { id: msStatusField; Layout.fillWidth: true; implicitHeight: 30; placeholderText: "active" }
                                    }
                                    CheckBox { id: msEnabledCheck; text: H.t(root.strings, "manualSubscriptionEnabled"); font.pixelSize: 11 }

                                    Label {
                                        Layout.topMargin: 3
                                        text: H.t(root.strings, "visibilityAndOrder")
                                        color: root.theme.text
                                        font.bold: true
                                        font.pixelSize: 11
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        Label {
                                            text: H.t(root.strings, "hiddenLimits") + ":"
                                            color: root.theme.muted
                                            font.pixelSize: 10
                                        }
                                        Label {
                                            id: hiddenLimitsLabel
                                            Layout.fillWidth: true
                                            color: root.theme.text
                                            font.pixelSize: 10
                                            elide: Text.ElideRight
                                        }
                                        Button {
                                            text: H.t(root.strings, "clearHidden")
                                            flat: true
                                            font.pixelSize: 10
                                            implicitHeight: 24
                                            onClicked: {
                                                root.mutateProvider(function (p) { p.hiddenLimits = []; });
                                                hiddenLimitsLabel.text = H.t(root.strings, "none");
                                            }
                                        }
                                    }
                                    Flow {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        Button {
                                            text: "↑ " + H.t(root.strings, "moveUp")
                                            flat: true
                                            font.pixelSize: 10
                                            implicitHeight: 26
                                            enabled: root.providerIndex(root.selectedId) > 0
                                            onClicked: root.moveSelected(-1)
                                        }
                                        Button {
                                            text: "↓ " + H.t(root.strings, "moveDown")
                                            flat: true
                                            font.pixelSize: 10
                                            implicitHeight: 26
                                            enabled: root.providerIndex(root.selectedId) < (root.draft.providers || []).length - 1
                                            onClicked: root.moveSelected(1)
                                        }
                                        Button {
                                            text: H.t(root.strings, "addAnotherAccount")
                                            flat: true
                                            font.pixelSize: 10
                                            implicitHeight: 26
                                            onClicked: {
                                                var p = root.currentProvider();
                                                if (p) root.addProvider(p.type);
                                            }
                                        }
                                        Button {
                                            text: H.t(root.strings, "clearKey")
                                            flat: true
                                            font.pixelSize: 10
                                            implicitHeight: 26
                                            onClicked: root.clearSelectedKey()
                                        }
                                    }

                                    Label {
                                        Layout.topMargin: 3
                                        text: H.t(root.strings, "dangerZone")
                                        color: root.theme.text
                                        font.bold: true
                                        font.pixelSize: 11
                                    }
                                    Flow {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        Button {
                                            text: H.t(root.strings, "disconnect")
                                            flat: true
                                            font.pixelSize: 10
                                            implicitHeight: 26
                                            onClicked: root.disconnectSelected()
                                        }
                                        Button {
                                            text: H.t(root.strings, "removeProvider")
                                            flat: true
                                            font.pixelSize: 10
                                            implicitHeight: 26
                                            onClicked: root.removeSelected()
                                        }
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.WordWrap
                                        text: H.t(root.strings, "disconnectHint")
                                        color: root.theme.muted
                                        font.pixelSize: 9
                                    }
                                    }
                                }
                            }
                        }

                        SectionCard {
                            visible: root.currentProvider() === null
                            Label {
                                text: H.t(root.strings, "noProviderSelected")
                                color: root.theme.muted
                                font.pixelSize: 11
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }
                        }
                    }
                }
            }

            // ============================================================ General
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0
                ScrollView {
                    id: generalScroll
                    focus: visible
                    activeFocusOnTab: true
                    Keys.onPressed: function(event) {
                        if (H.handleScrollKeys(event, generalScroll.contentItem)) event.accepted = true
                    }
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    contentWidth: availableWidth
                    contentHeight: generalContent.height
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    ScrollBar.vertical.policy: contentHeight > height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
                    Item {
                        id: generalContent
                        width: generalScroll.availableWidth
                        height: generalInner.implicitHeight + 24
                        ColumnLayout {
                            id: generalInner
                            x: 12
                            y: 10
                            width: parent.width - 24
                            spacing: 10

                            SectionCard {
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 7
                                    Label {
                                        text: H.t(root.strings, "appearanceAndLanguage")
                                        color: root.theme.text
                                        font.bold: true
                                        font.pixelSize: 12
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "language")
                                        AppCombo { id: langCombo; Layout.fillWidth: true; implicitHeight: 30; model: ["English", "Polski"] }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "theme")
                                        AppCombo { id: themeCombo; Layout.fillWidth: true; implicitHeight: 30; model: [H.t(root.strings, "themeSystem"), H.t(root.strings, "themeLight"), H.t(root.strings, "themeDark")] }
                                    }
                                    CheckBox { id: showRemainingCheck; text: H.t(root.strings, "defaultShowRemaining"); font.pixelSize: 11 }
                                    CheckBox { id: showPanelPercentCheck; text: H.t(root.strings, "showPercentInPanel"); font.pixelSize: 11 }
                                }
                            }

                            SectionCard {
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 7
                                    Label {
                                        text: H.t(root.strings, "refreshAndData")
                                        color: root.theme.text
                                        font.bold: true
                                        font.pixelSize: 12
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "refreshSeconds")
                                        TextField { id: refreshField; Layout.fillWidth: true; implicitHeight: 30; validator: IntValidator { bottom: 30; top: 86400 } }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "retentionDays")
                                        TextField { id: retentionField; Layout.fillWidth: true; implicitHeight: 30; validator: IntValidator { bottom: 1; top: 3650 } }
                                    }
                                    CheckBox { id: autostartCheck; text: H.t(root.strings, "autostart"); font.pixelSize: 11 }
                                }
                            }

                            SectionCard {
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 7
                                    Label {
                                        text: H.t(root.strings, "notificationsAndThresholds")
                                        color: root.theme.text
                                        font.bold: true
                                        font.pixelSize: 12
                                    }
                                    CheckBox { id: notificationsCheck; text: H.t(root.strings, "enableNotifications"); font.pixelSize: 11 }
                                    FormRow {
                                        label: H.t(root.strings, "warnThreshold")
                                        TextField { id: warnField; Layout.fillWidth: true; implicitHeight: 30; validator: IntValidator { bottom: 1; top: 95 } }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "highThreshold")
                                        TextField { id: highField; Layout.fillWidth: true; implicitHeight: 30; validator: IntValidator { bottom: 1; top: 99 } }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "criticalThreshold")
                                        TextField { id: critField; Layout.fillWidth: true; implicitHeight: 30; validator: IntValidator { bottom: 1; top: 100 } }
                                    }
                                }
                            }

                            SectionCard {
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 7
                                    Label {
                                        text: H.t(root.strings, "panelAndCurrency")
                                        color: root.theme.text
                                        font.bold: true
                                        font.pixelSize: 12
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "panelProvider")
                                        AppCombo {
                                            id: panelProviderCombo
                                            Layout.fillWidth: true
                                            implicitHeight: 30
                                            onActivated: {
                                                root.draft.panelProviderId = currentIndex > 0 ? root.draft.providers[currentIndex - 1].id : "";
                                                root.draft.panelLimitId = "";
                                                root.rebuildPanelLimits();
                                            }
                                        }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "panelLimit")
                                        AppCombo {
                                            id: panelLimitCombo
                                            Layout.fillWidth: true
                                            implicitHeight: 30
                                            onActivated: {
                                                var ids = root.panelLimitIds || [];
                                                root.draft.panelLimitId = (currentIndex >= 0 && currentIndex < ids.length) ? ids[currentIndex] : "";
                                            }
                                        }
                                    }
                                    FormRow {
                                        label: H.t(root.strings, "exchangeRates")
                                        TextField { id: ratesField; Layout.fillWidth: true; implicitHeight: 30; placeholderText: "EUR=1.08, GBP=1.27" }
                                    }
                                }
                            }
                        }
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    color: root.theme.card
                    border.color: root.theme.border
                    border.width: 1
                    implicitHeight: 50
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12
                        spacing: 8
                        AccentButton {
                            text: H.t(root.strings, "saveSettings")
                            enabled: !root.saveBusy
                            onClicked: root.saveGeneral()
                        }
                        BusyIndicator {
                            visible: root.saveBusy && root.pendingSaveTarget === "general"
                            running: visible
                            Layout.preferredWidth: 18
                            Layout.preferredHeight: 18
                            padding: 0
                        }
                        Label {
                            Layout.fillWidth: true
                            text: root.generalStatus
                            color: root.generalStatus.indexOf("ERROR") === 0 ? root.theme.red : root.theme.green
                            font.pixelSize: 11
                            elide: Text.ElideRight
                        }
                    }
                }
            }

            // ============================================================ Diagnostics
            ScrollView {
                id: diagScrollPage
                focus: visible
                activeFocusOnTab: true
                Keys.onPressed: function(event) {
                    if (H.handleScrollKeys(event, diagScrollPage.contentItem)) event.accepted = true
                }
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                contentHeight: diagContent.height
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: contentHeight > height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
                Item {
                    id: diagContent
                    width: diagScrollPage.availableWidth
                    height: diagInner.implicitHeight + 24
                    ColumnLayout {
                        id: diagInner
                        x: 12
                        y: 10
                        width: parent.width - 24
                        spacing: 10

                        SectionCard {
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                RowLayout {
                                    Layout.fillWidth: true
                                    Label {
                                        text: H.t(root.strings, "providerIssues")
                                        color: root.theme.text
                                        font.bold: true
                                        font.pixelSize: 13
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                    }
                                    Button {
                                        text: H.t(root.strings, "refresh")
                                        flat: true
                                        implicitHeight: 26
                                        font.pixelSize: 10
                                        onClicked: root.runDiagnostics()
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: root.providerIssues().length === 0
                                    text: H.t(root.strings, "noProviderIssues")
                                    color: root.theme.muted
                                    font.pixelSize: 11
                                    wrapMode: Text.WordWrap
                                }
                                Repeater {
                                    model: root.providerIssues()
                                    delegate: Rectangle {
                                        id: issueRow
                                        Layout.fillWidth: true
                                        color: issueMouse.containsMouse ? root.theme.card : root.theme.cardAlt
                                        radius: 6
                                        border.color: root.theme.border
                                        implicitHeight: issueCol.implicitHeight + 12
                                        MouseArea {
                                            id: issueMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                root.selectedId = modelData.id;
                                                root.populateProviderEditor();
                                                root.section = 0;
                                            }
                                        }
                                        ColumnLayout {
                                            id: issueCol
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.margins: 8
                                            spacing: 2
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 6
                                                Label {
                                                    text: modelData.name
                                                    color: root.theme.text
                                                    font.bold: true
                                                    font.pixelSize: 11
                                                    Layout.fillWidth: true
                                                    elide: Text.ElideRight
                                                }
                                                Label {
                                                    text: H.t(root.strings, "configureNow") + " ›"
                                                    color: root.theme.accent
                                                    font.pixelSize: 10
                                                }
                                            }
                                            Label {
                                                Layout.fillWidth: true
                                                wrapMode: Text.WordWrap
                                                text: modelData.detail
                                                color: modelData.color || root.theme.muted
                                                font.pixelSize: 10
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        SectionCard {
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                RowLayout {
                                    Layout.fillWidth: true
                                    Label {
                                        text: H.t(root.strings, "rawDiagnostics")
                                        color: root.theme.text
                                        font.bold: true
                                        font.pixelSize: 12
                                        Layout.fillWidth: true
                                    }
                                    BusyIndicator {
                                        visible: root.diagLoading
                                        running: root.diagLoading
                                        Layout.preferredWidth: 18
                                        Layout.preferredHeight: 18
                                        padding: 0
                                    }
                                    Button {
                                        text: root.diagLoading ? H.t(root.strings, "loadingDiagnostics") : H.t(root.strings, "refreshDiagnostics")
                                        flat: true
                                        implicitHeight: 26
                                        font.pixelSize: 10
                                        enabled: !root.diagLoading
                                        onClicked: root.runDiagnostics()
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: root.diagError.length > 0
                                    wrapMode: Text.WordWrap
                                    text: root.diagError
                                    color: root.theme.red
                                    font.pixelSize: 10
                                }
                                Rectangle {
                                    Layout.fillWidth: true
                                    color: root.theme.bg
                                    radius: 6
                                    border.color: root.theme.border
                                    implicitHeight: Math.max(90, diagArea.contentHeight + 20)
                                    TextArea {
                                        id: diagArea
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        anchors.margins: 8
                                        readOnly: true
                                        text: root.diagText
                                        font.family: "monospace"
                                        font.pixelSize: 9
                                        color: root.theme.text
                                        background: null
                                        wrapMode: TextArea.WrapAnywhere
                                        selectByMouse: true
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // ============================================================ About
            ScrollView {
                id: aboutScroll
                focus: visible
                activeFocusOnTab: true
                Keys.onPressed: function(event) {
                    if (H.handleScrollKeys(event, aboutScroll.contentItem)) event.accepted = true
                }
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                contentHeight: aboutContent.height
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ScrollBar.vertical.policy: contentHeight > height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
                Item {
                    id: aboutContent
                    width: aboutScroll.availableWidth
                    height: aboutInner.implicitHeight + 24
                    ColumnLayout {
                        id: aboutInner
                        x: 12
                        y: 10
                        width: parent.width - 24
                        spacing: 10

                        SectionCard {
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                Label {
                                    text: "AI Usage Monitor"
                                    color: root.theme.text
                                    font.bold: true
                                    font.pixelSize: 15
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                }
                                Label {
                                    text: H.t(root.strings, "aboutVersion") + " " + root.appVersion
                                    color: root.theme.accent
                                    font.pixelSize: 11
                                    font.bold: true
                                    Layout.fillWidth: true
                                }
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: H.t(root.strings, "aboutDescription")
                                    color: root.theme.muted
                                    font.pixelSize: 11
                                }
                            }
                        }

                        SectionCard {
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 7
                                Label {
                                    text: H.t(root.strings, "aboutAppInfo")
                                    color: root.theme.text
                                    font.bold: true
                                    font.pixelSize: 12
                                }
                                FormRow {
                                    label: H.t(root.strings, "aboutVersion")
                                    Label {
                                        Layout.fillWidth: true
                                        text: root.appVersion
                                        color: root.theme.text
                                        font.pixelSize: 11
                                        elide: Text.ElideRight
                                    }
                                }
                                FormRow {
                                    label: H.t(root.strings, "aboutConnection")
                                    Label {
                                        Layout.fillWidth: true
                                        text: root.daemonConnected ? H.t(root.strings, "daemonConnected") : H.t(root.strings, "standaloneMode")
                                        color: root.daemonConnected ? root.theme.green : root.theme.muted
                                        font.pixelSize: 11
                                        elide: Text.ElideRight
                                    }
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    SecondaryButton {
                                        text: H.t(root.strings, "aboutCopyInfo")
                                        onClicked: root.copyAboutInfo()
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: root.aboutStatus
                                        color: root.theme.green
                                        font.pixelSize: 10
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                        }

                        SectionCard {
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 7
                                Label {
                                    text: H.t(root.strings, "aboutLinks")
                                    color: root.theme.text
                                    font.bold: true
                                    font.pixelSize: 12
                                }
                                FormRow {
                                    label: H.t(root.strings, "aboutWebsite")
                                    Label {
                                        Layout.fillWidth: true
                                        text: "aiusage.atomcode.pl"
                                        color: root.theme.accent
                                        font.pixelSize: 11
                                        elide: Text.ElideRight
                                        MouseArea {
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: Qt.openUrlExternally("https://aiusage.atomcode.pl")
                                        }
                                    }
                                }
                                FormRow {
                                    label: H.t(root.strings, "aboutRepository")
                                    Label {
                                        Layout.fillWidth: true
                                        text: "github.com/Atom-66/AI-Usage-Monitor"
                                        color: root.theme.accent
                                        font.pixelSize: 11
                                        elide: Text.ElideRight
                                        MouseArea {
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: Qt.openUrlExternally("https://github.com/Atom-66/AI-Usage-Monitor")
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
}
