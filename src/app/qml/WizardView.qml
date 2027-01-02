import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "helpers.js" as H
import "subscriptions.js" as Sub

Rectangle {
    id: root
    property var scrollItem: wizardScroll.contentItem
    color: theme.bg
    property var theme
    property var strings
    property var settings: ({})
    property var providerTypes: ({})
    property var providersData: []
    property var setupInfo: ({})
    property bool installing: false
    property string installMessage: ""
    property bool hermesLoginBusy: false
    property string hermesLoginMessage: ""
    property string cliLoginMessage: ""
    property bool loginBusy: false
    property string loginMessage: ""
    property string loginProviderId: ""
    property bool firstRun: false
    property int step: 0
    property var draft: ({ providers: [] })
    property var selectedMap: ({})
    property int selectedCount: {
        var c = 0, m = root.selectedMap || {};
        for (var k in m) if (m[k] === true) ++c;
        return c;
    }
    property var subRows: []
    property string saveError: ""
    property bool finishPending: false
    property bool pendingConnect: false
    property string pendingConnectProviderId: ""
    property bool pendingConnectNeedsSecret: false
    property bool pendingConnectThenTest: true
    property bool pendingConnectSaveDone: false
    property bool pendingConnectSaveOk: false
    property string pendingConnectSaveMessage: ""
    property bool pendingConnectSecretDone: false
    property bool pendingConnectSecretOk: true
    property string pendingConnectSecretMessage: ""
    property var wizardMessages: ({})
    property var wizardErrors: ({})
    property var subErrors: ({})

    signal saveSettings(var obj)
    signal setSecret(string providerId, string secret)
    signal testProvider(string providerId)
    signal useExistingAuth(string providerId)
    signal installComponent(string component)
    signal loginProvider(string providerType)
    signal browserLoginRequested(string providerId, string providerType)
    signal hermesBrowserLogin(string providerId, string baseUrl)
    signal refreshSetupInfo()
    signal finishedSetup()
    signal cancelled()

    readonly property var preferredOrder: ["opencode-go", "openrouter", "antigravity", "hermes",
                                           "github-copilot", "codex", "claude-code",
                                           "deepseek", "openai", "anthropic", "gemini"]

    function typeKeys() {
        var out = [];
        var types = root.providerTypes || {};
        for (var i = 0; i < preferredOrder.length; ++i)
            if (types[preferredOrder[i]]) out.push(preferredOrder[i]);
        for (var k in types)
            if (out.indexOf(k) < 0) out.push(k);
        return out;
    }
    function metaFor(type) { return (root.providerTypes || {})[type] || ({ name: type }); }
    function providerForType(type) {
        var arr = root.draft.providers || [];
        for (var i = 0; i < arr.length; ++i)
            if (arr[i].type === type) return arr[i];
        return null;
    }
    function ensureProvider(type) {
        var p = providerForType(type);
        if (p) return p;
        var meta = metaFor(type);
        var id = type, n = 2;
        while (true) {
            var exists = false;
            for (var i = 0; i < root.draft.providers.length; ++i)
                if (root.draft.providers[i].id === id) exists = true;
            if (!exists) break;
            id = type + "-" + (n++);
        }
        var maxOrder = -1;
        for (var j = 0; j < root.draft.providers.length; ++j)
            maxOrder = Math.max(maxOrder, Number(root.draft.providers[j].order || 0));
        p = {
            id: id, type: type, name: meta.name || type, icon: meta.icon || type,
            accountLabel: "", secretKey: meta.secretKey || "", enabled: true,
            useEnvironment: false, envVar: meta.envVar || "", options: {},
            manualSubscription: {}, hiddenLimits: [], refreshSeconds: 0,
            notifications: {}, monthlyBudget: 0, budgetCurrency: "USD",
            lowBalanceThreshold: 0, order: maxOrder + 1
        };
        root.draft.providers.push(p);
        return p;
    }
    function detFor(type) {
        var info = root.setupInfo || {};
        var p = providerForType(type);
        var per = p ? (info.providers || {})[p.id] : null;
        var base = info[type] || ({});
        var out = {};
        for (var k in base) out[k] = base[k];
        if (per) for (var k2 in per) out[k2] = per[k2];
        return out;
    }
    function snapForType(type) {
        var p = providerForType(type);
        if (!p) return ({});
        var arr = root.providersData || [];
        for (var i = 0; i < arr.length; ++i)
            if (arr[i].id === p.id) return arr[i];
        return ({});
    }
    function selectedTypes() {
        var out = [];
        var keys = typeKeys();
        for (var i = 0; i < keys.length; ++i)
            if (root.selectedMap[keys[i]] === true) out.push(keys[i]);
        return out;
    }
    function isDetected(type) {
        var d = detFor(type);
        if (type === "opencode-go") return d.existingAuth === true || d.envPresent === true;
        if (type === "antigravity") return d.cliFound === true;
        if (type === "hermes") return d.localDbFound === true || d.remoteConfigured === true;
        if (type === "codex" || type === "claude-code") return d.authFound === true;
        return d.envPresent === true;
    }
    function hintKey(type) {
        var map = {
            "opencode-go": "authOpencodeGoHint", "openrouter": "authOpenRouterHint",
            "antigravity": "authAntigravityHint", "hermes": "authHermesHint",
            "github-copilot": "authCopilotHint", "codex": "authCodexHint",
            "claude-code": "authClaudeHint", "deepseek": "authDeepSeekHint",
            "openai": "authOpenAIHint", "anthropic": "authAnthropicHint",
            "gemini": "authGeminiHint"
        };
        return map[type] || "";
    }
    function linkKey(type) {
        var map = {
            "opencode-go": "authOpencodeGoLink", "openrouter": "authOpenRouterLink",
            "github-copilot": "authCopilotLink", "deepseek": "authDeepSeekLink",
            "openai": "authOpenAILink", "anthropic": "authAnthropicLink"
        };
        return map[type] || "";
    }
    function linkUrl(type) {
        var map = {
            "opencode-go": "https://opencode.ai/auth",
            "openrouter": "https://openrouter.ai/keys",
            "github-copilot": "https://github.com/settings/tokens",
            "deepseek": "https://platform.deepseek.com/api_keys",
            "openai": "https://platform.openai.com/settings/organization/admin-keys",
            "anthropic": "https://console.anthropic.com/settings/admin-keys"
        };
        return map[type] || "";
    }
    function extraHint(type) {
        if (type === "openrouter") return H.t(root.strings, "authOpenRouterScopes");
        if (type === "github-copilot") return H.t(root.strings, "authCopilotScopes");
        if (type === "antigravity") return H.t(root.strings, "authAntigravityInstallNote");
        if (type === "hermes") return H.t(root.strings, "remoteHermesHint");
        return "";
    }
    function initWizard() {
        root.draft = JSON.parse(JSON.stringify(root.settings || ({})));
        if (!root.draft.providers) root.draft.providers = [];
        var sel = {};
        var keys = typeKeys();
        for (var i = 0; i < keys.length; ++i) {
            var t = keys[i];
            var p = providerForType(t);
            if (!p) { sel[t] = false; continue; }
            var snap = snapForType(t);
            sel[t] = (H.isConfigured(snap) || root.isDetected(t)) && p.enabled !== false;
        }
        root.selectedMap = sel;
        root.step = 0;
        root.subRows = [];
        root.saveError = "";
        root.finishPending = false;
        root.pendingConnect = false;
        root.wizardMessages = {};
        root.wizardErrors = {};
    }
    function toggleType(type, on) {
        var m = {};
        for (var k in root.selectedMap) m[k] = root.selectedMap[k];
        m[type] = on;
        root.selectedMap = m;
        if (on) { var p = ensureProvider(type); if (p) p.enabled = true; }
    }
    function buildSubRows() {
        var rows = [];
        var types = selectedTypes();
        for (var i = 0; i < types.length; ++i) {
            var p = ensureProvider(types[i]);
            var ms = p.manualSubscription || {};
            var f = Sub.formFromManual(ms);
            rows.push({
                type: types[i], providerId: p.id,
                name: f.name || (metaFor(types[i]).name || types[i]),
                price: f.price,
                currency: f.currency,
                renewal: f.renewsAt,
                period: f.billingPeriod
            });
        }
        root.subRows = rows;
        root.subErrors = ({});
    }
    function subErrorFor(providerId) { return (root.subErrors && root.subErrors[providerId]) || ""; }
    function firstSubError() {
        for (var k in (root.subErrors || {}))
            if (root.subErrors[k]) return root.subErrors[k];
        return "";
    }
    function clearSubError(providerId) {
        if (!root.subErrors || !root.subErrors[providerId]) return;
        var copy = {};
        for (var k in root.subErrors)
            if (k !== providerId) copy[k] = root.subErrors[k];
        root.subErrors = copy;
        if (root.saveError.length > 0) root.saveError = "";
    }
    // Validates and applies every subscription row. Returns false and records
    // localized per-row errors without touching the draft when any row is invalid.
    function applySubRows() {
        var rows = root.subRows || [];
        var built = [];
        var errors = {};
        for (var i = 0; i < rows.length; ++i) {
            var r = rows[i];
            var p = null;
            for (var j = 0; j < root.draft.providers.length; ++j)
                if (root.draft.providers[j].id === r.providerId) p = root.draft.providers[j];
            if (!p) continue;
            var existing = p.manualSubscription || {};
            var hasAny = Sub.trim(r.name).length > 0 || Sub.trim(r.price).length > 0 || Sub.trim(r.renewal).length > 0;
            var res = Sub.buildManualSubscription({
                name: r.name, price: r.price, currency: r.currency,
                billingPeriod: r.period, renewsAt: r.renewal,
                expiresAt: Sub.dateInputFromIso(existing.expiresAt),
                status: existing.status || "active",
                enabled: hasAny
            });
            if (!res.ok) {
                errors[p.id] = Sub.firstError(res.errors, function (k) { return H.t(root.strings, k); });
                continue;
            }
            built.push({ provider: p, ms: res.value });
        }
        root.subErrors = errors;
        for (var k in errors)
            if (errors[k]) return false;
        for (var b = 0; b < built.length; ++b)
            built[b].provider.manualSubscription = built[b].ms;
        return true;
    }
    function applySelectionAndSave() {
        var keys = typeKeys();
        for (var i = 0; i < keys.length; ++i) {
            var t = keys[i];
            var p = providerForType(t);
            if (p) p.enabled = root.selectedMap[t] === true;
        }
        if (!root.applySubRows()) {
            root.saveError = root.firstSubError() || H.t(root.strings, "errSubscriptionName");
            return;
        }
        root.draft.onboardingComplete = true;
        root.finishPending = true;
        root.saveError = "";
        root.saveSettings(root.draft);
    }
    function skipSetup() {
        if (!root.applySubRows()) {
            root.saveError = root.firstSubError() || H.t(root.strings, "errSubscriptionName");
            return;
        }
        root.finishPending = true;
        root.saveError = "";
        root.draft.onboardingComplete = true;
        root.saveSettings(root.draft);
    }
    function messageFor(providerId) {
        return (root.wizardMessages || {})[providerId] || "";
    }
    function messageIsError(providerId) {
        return (root.wizardErrors || {})[providerId] === true;
    }
    function setProviderMessage(providerId, text, isError) {
        var msgs = {};
        for (var k in root.wizardMessages) msgs[k] = root.wizardMessages[k];
        var errs = {};
        for (var e in root.wizardErrors) errs[e] = root.wizardErrors[e];
        if (text && text.length > 0) {
            msgs[providerId] = text;
            errs[providerId] = isError === true;
        } else {
            delete msgs[providerId];
            delete errs[providerId];
        }
        root.wizardMessages = msgs;
        root.wizardErrors = errs;
    }
    function validHttpUrl(url) {
        return /^https?:\/\/[^\s]+$/i.test(String(url || "").trim());
    }
    function beginConnect(providerId, secret, thenTest) {
        root.pendingConnect = true;
        root.pendingConnectProviderId = providerId;
        root.pendingConnectNeedsSecret = secret.length > 0;
        root.pendingConnectThenTest = thenTest !== false;
        root.pendingConnectSaveDone = false;
        root.pendingConnectSaveOk = false;
        root.pendingConnectSaveMessage = "";
        root.pendingConnectSecretDone = secret.length === 0;
        root.pendingConnectSecretOk = true;
        root.pendingConnectSecretMessage = "";
        root.setProviderMessage(providerId, H.t(root.strings, "savingKey"), false);
        root.saveSettings(root.draft);
        if (secret.length > 0)
            root.setSecret(providerId, secret);
    }
    function connectWithKey(providerId, secret, thenTest) {
        var p = providerForTypeForId(providerId);
        if (!p) return;
        var key = String(secret || "").trim();
        if (key.length === 0) {
            root.setProviderMessage(providerId, H.t(root.strings, "errApiKeyRequired"), true);
            return;
        }
        p.enabled = true;
        root.beginConnect(providerId, key, thenTest);
    }
    function reconcileConnect() {
        if (!root.pendingConnect) return;
        if (!root.pendingConnectSaveDone) return;
        if (root.pendingConnectNeedsSecret && !root.pendingConnectSecretDone) return;
        var providerId = root.pendingConnectProviderId;
        var saveOk = root.pendingConnectSaveOk;
        var secretOk = !root.pendingConnectNeedsSecret || root.pendingConnectSecretOk;
        var thenTest = root.pendingConnectThenTest;
        var msg = !secretOk ? root.pendingConnectSecretMessage : root.pendingConnectSaveMessage;
        root.pendingConnect = false;
        if (!saveOk || !secretOk) {
            if (!msg || msg.length === 0)
                msg = H.t(root.strings, "wizardConnectFailed").replace("%1", "");
            root.setProviderMessage(providerId, msg, true);
            return;
        }
        root.setProviderMessage(providerId, H.t(root.strings, "testingConnection"), false);
        if (thenTest) root.testProvider(providerId);
    }
    function providerForTypeForId(providerId) {
        var arr = root.draft.providers || [];
        for (var i = 0; i < arr.length; ++i)
            if (arr[i].id === providerId) return arr[i];
        return null;
    }
    function useExisting(providerId) {
        var p = providerForTypeForId(providerId);
        if (p) p.enabled = true;
        root.saveSettings(root.draft);
        root.useExistingAuth(providerId);
    }
    function testAccount(providerId) {
        var p = providerForTypeForId(providerId);
        if (p) p.enabled = true;
        root.saveSettings(root.draft);
        root.testProvider(providerId);
    }
    function connectHermes(url, token) {
        var p = providerForType("hermes");
        if (!p) p = ensureProvider("hermes");
        if (!p.options) p.options = {};
        var u = String(url || "").trim();
        var tok = String(token || "").trim();
        if (u.length > 0 && !root.validHttpUrl(u)) {
            root.setProviderMessage(p.id, H.t(root.strings, "errUrl"), true);
            return;
        }
        if (tok.length > 0 && u.length === 0) {
            root.setProviderMessage(p.id, H.t(root.strings, "errUrlRequired"), true);
            return;
        }
        p.options.baseUrl = u;
        p.enabled = true;
        root.beginConnect(p.id, tok, true);
    }

    Connections {
        target: controller
        function onSettingsSaveFinished(success, message) {
            if (root.pendingConnect) {
                root.pendingConnectSaveDone = true;
                root.pendingConnectSaveOk = success;
                root.pendingConnectSaveMessage = success ? ""
                    : H.t(root.strings, "wizardConnectFailed").replace("%1", message);
                root.reconcileConnect();
                return;
            }
            if (root.finishPending) {
                root.finishPending = false;
                if (success) {
                    root.saveError = "";
                    root.finishedSetup();
                } else {
                    root.saveError = H.t(root.strings, "saveSettingsFailed").replace("%1", message);
                }
                return;
            }
            root.saveError = success ? ""
                : H.t(root.strings, "saveSettingsFailed").replace("%1", message);
        }
        function onSecretOperationFinished(operation, providerId, success, message) {
            if (operation === "setSecret") {
                if (!root.pendingConnect || !root.pendingConnectNeedsSecret) return;
                if (providerId !== root.pendingConnectProviderId) return;
                if (root.pendingConnectSecretDone) return;
                root.pendingConnectSecretDone = true;
                root.pendingConnectSecretOk = success;
                root.pendingConnectSecretMessage = success ? "" : message;
                root.reconcileConnect();
                return;
            }
            if (operation === "useExistingAuth") {
                if (!root.providerForTypeForId(providerId)) return;
                root.setProviderMessage(providerId,
                    success ? H.t(root.strings, "existingAuthUsed") : message, !success);
            }
        }
        function onProviderOperationFinished(operation, providerId, success, message) {
            if (operation !== "refreshProvider") return;
            if (!root.providerForTypeForId(providerId)) return;
            var msg = success
                    ? (message.indexOf("rate limited") >= 0 ? message : H.t(root.strings, "connectionTestStarted"))
                    : message;
            root.setProviderMessage(providerId, msg, !success);
        }
    }
    function statusLine(type) {
        var s = snapForType(type);
        if (!s || !s.id || !s.updatedAt) return "";
        return H.shortStatusText(s, root.strings);
    }
    function statusColorFor(type) {
        var s = snapForType(type);
        return H.statusColor(s && s.id ? s : {}, root.theme);
    }

    onVisibleChanged: if (visible) initWizard()
    Component.onCompleted: if (visible) initWizard()

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            color: root.theme.card
            border.color: root.theme.border; border.width: 1
            implicitHeight: headCol.implicitHeight + 18
            ColumnLayout {
                id: headCol
                anchors.fill: parent; anchors.margins: 12; spacing: 6
                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        text: H.t(root.strings, "wizardTitle")
                        color: root.theme.text; font.bold: true; font.pixelSize: 15
                        elide: Text.ElideRight; Layout.fillWidth: true
                    }
                    Button {
                        text: "✕"; flat: true; implicitWidth: 30; implicitHeight: 28
                        onClicked: root.cancelled()
                    }
                }
                RowLayout {
                    Layout.fillWidth: true; spacing: 4
                    Repeater {
                        model: [["wizardStepProviders", 0], ["wizardStepConfigure", 1],
                                ["wizardStepSubscriptions", 2], ["wizardStepFinish", 3]]
                        delegate: Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: 22; radius: 5
                            color: root.step === modelData[1] ? root.theme.accent : root.theme.cardAlt
                            Label {
                                anchors.centerIn: parent
                                width: Math.max(0, parent.width - 8)
                                horizontalAlignment: Text.AlignHCenter
                                text: H.t(root.strings, modelData[0])
                                color: root.step === modelData[1] ? "#ffffff" : root.theme.muted
                                font.pixelSize: 9; font.bold: root.step === modelData[1]
                                elide: Text.ElideRight
                            }
                        }
                    }
                }
            }
        }

        ScrollView {
            id: wizardScroll
                    focus: visible
            activeFocusOnTab: true
            Keys.onPressed: function(event) {
                if (H.handleScrollKeys(event, wizardScroll.contentItem)) event.accepted = true
            }
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            contentHeight: wizardContent.height
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ScrollBar.vertical.policy: contentHeight > height ? ScrollBar.AlwaysOn : ScrollBar.AsNeeded
            Item {
                id: wizardContent
                width: wizardScroll.availableWidth
                height: wizardCol.implicitHeight + 28
                ColumnLayout {
                    id: wizardCol
                    x: 12; y: 10
                    width: parent.width - 24
                    spacing: 10

                    // Step 0: choose services
                    Label {
                        visible: root.step === 0
                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                        text: H.t(root.strings, "wizardWelcomeText")
                        color: root.theme.text; font.pixelSize: 11
                    }
                    Label {
                        visible: root.step === 0
                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                        text: H.t(root.strings, "wizardSelectProvidersHint")
                        color: root.theme.muted; font.pixelSize: 10
                    }
                    Repeater {
                        model: root.step === 0 ? root.typeKeys() : []
                        delegate: Rectangle {
                            Layout.fillWidth: true
                            property bool isSelected: root.selectedMap[modelData] === true
                            color: isSelected ? root.theme.cardAlt : root.theme.card
                            radius: 8
                            border.color: isSelected ? root.theme.accent : root.theme.border
                            border.width: isSelected ? 1.5 : 1
                            implicitHeight: svcRow.implicitHeight + 14
                            RowLayout {
                                id: svcRow
                                anchors.fill: parent; anchors.margins: 7; spacing: 8
                                Rectangle {
                                    width: 28; height: 28; radius: 7
                                    color: H.providerColor(modelData, root.theme)
                                    Label {
                                        anchors.centerIn: parent
                                        text: (root.metaFor(modelData).name || modelData).substring(0, 1).toUpperCase()
                                        color: "#ffffff"; font.bold: true
                                    }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true; spacing: 1
                                    Label {
                                        text: root.metaFor(modelData).name || modelData
                                        color: root.theme.text; font.bold: true; font.pixelSize: 12
                                        elide: Text.ElideRight; Layout.fillWidth: true
                                    }
                                    Label {
                                        text: H.t(root.strings, root.hintKey(modelData))
                                        color: root.theme.muted; font.pixelSize: 9
                                        wrapMode: Text.WordWrap; Layout.fillWidth: true
                                    }
                                    Label {
                                        visible: root.isDetected(modelData)
                                        text: modelData === "opencode-go" ? H.t(root.strings, "existingAuthDetected")
                                              : modelData === "antigravity" ? H.t(root.strings, "authAntigravityExisting")
                                              : modelData === "hermes" ? H.t(root.strings, "authHermesLocalFound")
                                              : modelData === "codex" ? H.t(root.strings, "authCodexExisting")
                                              : modelData === "claude-code" ? H.t(root.strings, "authClaudeExisting")
                                              : H.t(root.strings, "wizardDetected")
                                        color: root.theme.accent; font.pixelSize: 9; font.bold: true
                                        wrapMode: Text.WordWrap; Layout.fillWidth: true
                                    }
                                }
                                CheckBox {
                                    checked: root.selectedMap[modelData] === true
                                    onToggled: root.toggleType(modelData, checked)
                                }
                            }
                        }
                    }
                    Label {
                        visible: root.step === 0 && root.selectedCount === 0
                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                        text: H.t(root.strings, "wizardSelectAtLeast")
                        color: root.theme.muted; font.pixelSize: 10
                    }

                    // Step 1: accounts
                    Repeater {
                        model: root.step === 1 ? root.selectedTypes() : []
                        delegate: Rectangle {
                            id: accountCard
                            Layout.fillWidth: true
                            color: root.theme.card; radius: 8; border.color: root.theme.border
                            implicitHeight: accCol.implicitHeight + 16
                            property string ptype: modelData
                            property var prov: root.ensureProvider(modelData)
                            property var det: root.detFor(modelData)
                            property string provId: prov ? prov.id : modelData

                            ColumnLayout {
                                id: accCol
                                anchors.fill: parent; anchors.margins: 8; spacing: 5
                                RowLayout {
                                    Layout.fillWidth: true; spacing: 6
                                    Rectangle {
                                        width: 24; height: 24; radius: 6
                                        color: H.providerColor(accountCard.ptype, root.theme)
                                        Label {
                                            anchors.centerIn: parent
                                            text: (root.metaFor(accountCard.ptype).name || accountCard.ptype).substring(0, 1).toUpperCase()
                                            color: "#ffffff"; font.bold: true; font.pixelSize: 11
                                        }
                                    }
                                    Label {
                                        text: root.metaFor(accountCard.ptype).name || accountCard.ptype
                                        color: root.theme.text; font.bold: true; font.pixelSize: 12
                                        Layout.fillWidth: true; elide: Text.ElideRight
                                    }
                                    Label {
                                        text: root.statusLine(accountCard.ptype)
                                        visible: text.length > 0
                                        color: root.statusColorFor(accountCard.ptype)
                                        font.pixelSize: 10; font.bold: true
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                                    text: H.t(root.strings, root.hintKey(accountCard.ptype))
                                    color: root.theme.muted; font.pixelSize: 10
                                }
                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                                    visible: root.extraHint(accountCard.ptype).length > 0
                                    text: root.extraHint(accountCard.ptype)
                                    color: root.theme.muted; font.pixelSize: 9
                                }

                                // Antigravity CLI detection / install / login
                                ColumnLayout {
                                    Layout.fillWidth: true; spacing: 5
                                    visible: accountCard.ptype === "antigravity"
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                                        text: accountCard.det.cliFound === true
                                              ? H.t(root.strings, "authAntigravityExisting")
                                              : H.t(root.strings, "componentMissingHint")
                                        color: accountCard.det.cliFound === true ? root.theme.accent : root.theme.orange
                                        font.pixelSize: 10; font.bold: true
                                    }
                                    Flow {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        Button {
                                            visible: accountCard.det.cliFound !== true
                                            text: root.installing ? H.t(root.strings, "wizardInstalling") : H.t(root.strings, "wizardInstallComponent")
                                            enabled: !root.installing
                                            onClicked: root.installComponent("antigravity-cli")
                                        }
                                        Button {
                                            visible: accountCard.det.cliFound === true
                                            text: H.t(root.strings, "wizardRunLogin")
                                            onClicked: root.loginProvider("antigravity")
                                        }
                                        Button {
                                            visible: accountCard.det.cliFound === true
                                            text: H.t(root.strings, "testConnection")
                                            onClicked: root.testAccount(accountCard.provId)
                                        }
                                        Button {
                                            text: H.t(root.strings, "wizardRetryDetection")
                                            flat: true
                                            onClicked: root.refreshSetupInfo()
                                        }
                                    }
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                                        visible: root.cliLoginMessage.length > 0
                                        text: root.cliLoginMessage
                                        color: root.theme.muted; font.pixelSize: 9
                                    }
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                                        visible: root.installMessage.length > 0
                                        text: root.installMessage
                                        color: root.theme.muted; font.pixelSize: 9
                                    }
                                }

                                // OpenCode Go existing auth
                                ColumnLayout {
                                    Layout.fillWidth: true; spacing: 5
                                    visible: accountCard.ptype === "opencode-go" && accountCard.det.existingAuth === true
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                                        text: H.t(root.strings, "wizardUseExistingHint")
                                        color: root.theme.accent; font.pixelSize: 10
                                    }
                                    Flow {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        PrimaryButton {
                                            theme: root.theme
                                            text: root.loginBusy && root.loginProviderId === accountCard.provId
                                                  ? H.t(root.strings, "browserLoginWaiting")
                                                  : H.t(root.strings, "browserLogin")
                                            enabled: !root.loginBusy
                                            onClicked: {
                                                root.browserLoginRequested(accountCard.provId, "opencode-go");
                                            }
                                        }
                                        PrimaryButton {
                                            theme: root.theme
                                            visible: accountCard.det.existingAuth === true
                                            text: H.t(root.strings, "wizardUseExisting")
                                            enabled: !root.loginBusy
                                            onClicked: root.useExisting(accountCard.provId)
                                        }
                                        Button {
                                            text: H.t(root.strings, "testConnection")
                                            flat: true
                                            enabled: !root.loginBusy
                                            onClicked: root.testAccount(accountCard.provId)
                                        }
                                    }
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                                        visible: root.loginProviderId === accountCard.provId && root.loginMessage.length > 0
                                        text: root.loginProviderId === accountCard.provId ? root.loginMessage : ""
                                        color: root.theme.accent; font.pixelSize: 9
                                    }
                                }

                                // Hermes local / remote
                                ColumnLayout {
                                    Layout.fillWidth: true; spacing: 5
                                    visible: accountCard.ptype === "hermes"
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                                        text: accountCard.det.localDbFound === true
                                              ? H.t(root.strings, "authHermesLocalFound")
                                              : H.t(root.strings, "authHermesLocalMissing")
                                        color: accountCard.det.localDbFound === true ? root.theme.accent : root.theme.muted
                                        font.pixelSize: 10
                                    }
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                                        text: H.t(root.strings, "wizardServerUrl")
                                        color: root.theme.muted; font.pixelSize: 10
                                    }
                                    TextField {
                                        id: hermesUrlField
                                        Layout.fillWidth: true
                                        placeholderText: H.t(root.strings, "wizardServerUrlHint")
                                        text: (accountCard.prov.options && accountCard.prov.options.baseUrl)
                                              ? accountCard.prov.options.baseUrl : ""
                                    }
                                    TextField {
                                        id: hermesTokenField
                                        Layout.fillWidth: true
                                        echoMode: TextInput.Password
                                        placeholderText: H.t(root.strings, "wizardTokenHint")
                                    }
                                    Flow {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        PrimaryButton {
                                            theme: root.theme
                                            text: root.hermesLoginBusy ? H.t(root.strings, "hermesLoginWaiting") : H.t(root.strings, "hermesBrowserLogin")
                                            enabled: !root.hermesLoginBusy
                                            onClicked: root.hermesBrowserLogin(accountCard.provId, hermesUrlField.text)
                                        }
                                        Button {
                                            text: H.t(root.strings, "testConnection")
                                            flat: true
                                            onClicked: root.testAccount(accountCard.provId)
                                        }
                                    }
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                                        visible: root.hermesLoginMessage.length > 0
                                        text: root.hermesLoginMessage
                                        color: root.theme.muted; font.pixelSize: 9
                                    }
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                                        text: H.t(root.strings, "hermesBrowserLoginHint")
                                        color: root.theme.muted; font.pixelSize: 9
                                    }
                                    RowLayout {
                                        spacing: 6
                                        Button {
                                            text: H.t(root.strings, "wizardSaveAndTest")
                                            highlighted: false
                                            onClicked: root.connectHermes(hermesUrlField.text, hermesTokenField.text)
                                        }
                                    }
                                }

                                // Existing CLI sessions for Codex / Claude
                                ColumnLayout {
                                    Layout.fillWidth: true; spacing: 5
                                    visible: accountCard.ptype === "codex" || accountCard.ptype === "claude-code"
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                                        text: accountCard.det.authFound === true
                                              ? H.t(root.strings, accountCard.ptype === "codex" ? "authCodexExisting" : "authClaudeExisting")
                                              : H.t(root.strings, accountCard.ptype === "codex" ? "authCodexHint" : "authClaudeHint")
                                        color: accountCard.det.authFound === true ? root.theme.accent : root.theme.muted
                                        font.pixelSize: 10
                                    }
                                    Flow {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        PrimaryButton {
                                            theme: root.theme
                                            visible: accountCard.ptype === "codex"
                                            text: root.loginBusy && root.loginProviderId === accountCard.provId
                                                  ? H.t(root.strings, "browserLoginWaiting")
                                                  : H.t(root.strings, "browserLogin")
                                            enabled: !root.loginBusy
                                            onClicked: {
                                                root.browserLoginRequested(accountCard.provId, "codex");
                                            }
                                        }
                                        Button {
                                            text: H.t(root.strings, "testConnection")
                                            highlighted: accountCard.det.authFound === true
                                            enabled: !root.loginBusy
                                            onClicked: root.testAccount(accountCard.provId)
                                        }
                                        Button {
                                            text: H.t(root.strings, "wizardRetryDetection")
                                            flat: true
                                            onClicked: root.refreshSetupInfo()
                                        }
                                    }
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                                        visible: accountCard.ptype === "codex"
                                                 && root.loginProviderId === accountCard.provId && root.loginMessage.length > 0
                                        text: root.loginProviderId === accountCard.provId ? root.loginMessage : ""
                                        color: root.theme.accent; font.pixelSize: 9
                                    }
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                                        visible: accountCard.ptype === "codex"
                                        text: H.t(root.strings, "browserLoginHint")
                                        color: root.theme.muted; font.pixelSize: 9
                                    }
                                }

                                // API key providers
                                ColumnLayout {
                                    Layout.fillWidth: true; spacing: 5
                                    visible: ["openrouter", "github-copilot", "deepseek", "openai", "anthropic"].indexOf(accountCard.ptype) >= 0
                                    TextField {
                                        id: apiKeyField
                                        Layout.fillWidth: true
                                        echoMode: TextInput.Password
                                        placeholderText: H.t(root.strings, "wizardApiKey")
                                    }
                                    Flow {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        PrimaryButton {
                                            theme: root.theme
                                            text: H.t(root.strings, "wizardSaveAndTest")
                                            onClicked: root.connectWithKey(accountCard.provId, apiKeyField.text, true)
                                        }
                                        Button {
                                            text: H.t(root.strings, "testConnection")
                                            flat: true
                                            onClicked: root.testAccount(accountCard.provId)
                                        }
                                        Button {
                                            visible: root.linkKey(accountCard.ptype).length > 0
                                            text: H.t(root.strings, "openKeyPage") + " ↗"
                                            flat: true
                                            font.pixelSize: 10
                                            onClicked: Qt.openUrlExternally(root.linkUrl(accountCard.ptype))
                                        }
                                    }
                                }

                                // OpenCode Go key input (also when existing auth exists)
                                ColumnLayout {
                                    Layout.fillWidth: true; spacing: 5
                                    visible: accountCard.ptype === "opencode-go"
                                    TextField {
                                        id: opencodeKeyField
                                        Layout.fillWidth: true
                                        echoMode: TextInput.Password
                                        placeholderText: H.t(root.strings, "wizardApiKey")
                                    }
                                    Flow {
                                        Layout.fillWidth: true
                                        spacing: 6
                                        Button {
                                            text: H.t(root.strings, "wizardSaveAndTest")
                                            highlighted: accountCard.det.existingAuth !== true
                                            enabled: !root.loginBusy
                                            onClicked: root.connectWithKey(accountCard.provId, opencodeKeyField.text, true)
                                        }
                                        Button {
                                            text: H.t(root.strings, "testConnection")
                                            flat: true
                                            enabled: !root.loginBusy
                                            onClicked: root.testAccount(accountCard.provId)
                                        }
                                        Button {
                                            text: H.t(root.strings, "authOpencodeGoLink") + " ↗"
                                            flat: true
                                            font.pixelSize: 10
                                            onClicked: Qt.openUrlExternally(root.linkUrl(accountCard.ptype))
                                        }
                                    }
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                                        text: H.t(root.strings, "browserLoginHint")
                                        color: root.theme.muted; font.pixelSize: 9
                                    }
                                }

                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                                    visible: accountCard.ptype === "gemini"
                                    text: H.t(root.strings, "unavailable") + " — " + H.t(root.strings, "authGeminiHint")
                                    color: root.theme.muted; font.pixelSize: 10
                                }
                                Label {
                                    objectName: "wizardProviderMessage"
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                                    visible: root.messageFor(accountCard.provId).length > 0
                                    text: root.messageFor(accountCard.provId)
                                    color: root.messageIsError(accountCard.provId) ? root.theme.red : root.theme.muted
                                    font.pixelSize: 10
                                }
                            }
                        }
                    }

                    // Step 2: subscriptions
                    Label {
                        visible: root.step === 2
                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                        text: H.t(root.strings, "wizardSubscriptionHint")
                        color: root.theme.muted; font.pixelSize: 10
                    }
                    Repeater {
                        model: root.step === 2 ? root.subRows : []
                        delegate: Rectangle {
                            Layout.fillWidth: true
                            color: root.theme.card; radius: 8; border.color: root.theme.border
                            implicitHeight: subCol.implicitHeight + 14
                            ColumnLayout {
                                id: subCol
                                anchors.fill: parent; anchors.margins: 7; spacing: 4
                                Label { text: root.metaFor(modelData.type).name || modelData.type; color: root.theme.text; font.bold: true; font.pixelSize: 12 }
                                GridLayout {
                                    columns: 2; columnSpacing: 8; rowSpacing: 4; Layout.fillWidth: true
                                    Label { text: H.t(root.strings, "subscriptionName"); color: root.theme.muted; font.pixelSize: 10 }
                                    TextField { objectName: "wizardSubName"; Layout.fillWidth: true; text: modelData.name; onTextEdited: { modelData.name = text; root.clearSubError(modelData.providerId); } }
                                    Label { text: H.t(root.strings, "subscriptionPrice"); color: root.theme.muted; font.pixelSize: 10 }
                                    TextField { objectName: "wizardSubPrice"; Layout.fillWidth: true; text: modelData.price; placeholderText: H.t(root.strings, "wizardOptional"); onTextEdited: { modelData.price = text; root.clearSubError(modelData.providerId); } }
                                    Label { text: H.t(root.strings, "currency"); color: root.theme.muted; font.pixelSize: 10 }
                                    TextField { objectName: "wizardSubCurrency"; Layout.fillWidth: true; text: modelData.currency; onTextEdited: { modelData.currency = text; root.clearSubError(modelData.providerId); } }
                                    Label { text: H.t(root.strings, "subscriptionRenewal"); color: root.theme.muted; font.pixelSize: 10 }
                                    TextField { objectName: "wizardSubRenewal"; Layout.fillWidth: true; text: modelData.renewal; placeholderText: "YYYY-MM-DD"; onTextEdited: { modelData.renewal = text; root.clearSubError(modelData.providerId); } }
                                    Label { text: H.t(root.strings, "subscriptionPeriod"); color: root.theme.muted; font.pixelSize: 10 }
                                    ComboBox {
                                        Layout.fillWidth: true
                                        model: [H.t(root.strings, "monthly"), H.t(root.strings, "yearly")]
                                        currentIndex: modelData.period === "yearly" ? 1 : 0
                                        onActivated: modelData.period = currentIndex === 1 ? "yearly" : "monthly"
                                    }
                                }
                                Label {
                                    objectName: "wizardSubError"
                                    Layout.fillWidth: true; wrapMode: Text.WordWrap
                                    visible: root.subErrorFor(modelData.providerId).length > 0
                                    text: root.subErrorFor(modelData.providerId)
                                    color: root.theme.red; font.pixelSize: 10
                                }
                            }
                        }
                    }
                    Label {
                        visible: root.step === 2 && root.subRows.length === 0
                        Layout.fillWidth: true
                        text: H.t(root.strings, "wizardSelectAtLeast")
                        color: root.theme.muted; font.pixelSize: 10
                    }

                    // Step 3: summary
                    Repeater {
                        model: root.step === 3 ? root.selectedTypes() : []
                        delegate: Rectangle {
                            Layout.fillWidth: true
                            color: root.theme.card; radius: 8; border.color: root.theme.border
                            implicitHeight: sumRow.implicitHeight + 14
                            RowLayout {
                                id: sumRow
                                anchors.fill: parent; anchors.margins: 7; spacing: 8
                                Label {
                                    Layout.fillWidth: true; elide: Text.ElideRight
                                    text: root.metaFor(modelData).name || modelData
                                    color: root.theme.text; font.bold: true; font.pixelSize: 11
                                }
                                Label {
                                    text: {
                                        var s = root.snapForType(modelData);
                                        if (!s || !s.id || !s.updatedAt) return H.t(root.strings, "wizardSummaryUnknown");
                                        if (H.shortStatusKey(s) === "statusOk") return H.t(root.strings, "wizardSummaryConfigured");
                                        return H.shortStatusText(s, root.strings);
                                    }
                                    color: root.statusColorFor(modelData)
                                    font.pixelSize: 10; font.bold: true
                                }
                                Button {
                                    text: H.t(root.strings, "testConnection")
                                    flat: true; font.pixelSize: 10
                                    onClicked: {
                                        var p = root.ensureProvider(modelData);
                                        if (p) root.testProvider(p.id);
                                    }
                                }
                            }
                        }
                    }
                    Button {
                        visible: root.step === 3
                        text: H.t(root.strings, "wizardTestAll")
                        flat: true
                        onClicked: {
                            var types = root.selectedTypes();
                            for (var i = 0; i < types.length; ++i) {
                                var p = root.ensureProvider(types[i]);
                                if (p) root.testProvider(p.id);
                            }
                        }
                    }
                    Label {
                        visible: root.step === 3
                        Layout.fillWidth: true; wrapMode: Text.WordWrap
                        text: H.t(root.strings, "wizardDoneText")
                        color: root.theme.muted; font.pixelSize: 10
                    }
                }
            }
        }

        // Footer navigation
        Rectangle {
            Layout.fillWidth: true
            color: root.theme.card
            border.color: root.theme.border; border.width: 1
            implicitHeight: navRow.implicitHeight + 16
            RowLayout {
                id: navRow
                anchors.fill: parent; anchors.margins: 8; spacing: 6
                Button {
                    visible: root.step > 0
                    text: "‹ " + H.t(root.strings, "wizardBack")
                    flat: true
                    onClicked: root.step = Math.max(0, root.step - 1)
                }
                Label {
                    objectName: "wizardSaveError"
                    Layout.fillWidth: true
                    visible: root.saveError.length > 0
                    text: root.saveError
                    color: root.theme.red
                    font.pixelSize: 10
                    wrapMode: Text.WordWrap
                    elide: Text.ElideRight
                }
                Item { Layout.fillWidth: true }
                Button {
                    visible: root.step < 3
                    text: H.t(root.strings, "wizardSkip")
                    flat: true
                    font.pixelSize: 10
                    onClicked: root.skipSetup()
                }
                PrimaryButton {
                    theme: root.theme
                    visible: root.step < 3
                    text: H.t(root.strings, "wizardNext") + " ›"
                    enabled: root.step !== 0 || root.selectedCount > 0
                    onClicked: {
                        if (root.step === 0) {
                            var types = root.selectedTypes();
                            for (var i = 0; i < types.length; ++i) root.ensureProvider(types[i]);
                        } else if (root.step === 1) {
                            root.buildSubRows();
                        } else if (root.step === 2) {
                            if (!root.applySubRows()) return;
                        }
                        root.step += 1;
                    }
                }
                PrimaryButton {
                    theme: root.theme
                    visible: root.step === 3
                    text: H.t(root.strings, "wizardFinish")
                    onClicked: root.applySelectionAndSave()
                }
            }
        }
    }
}
