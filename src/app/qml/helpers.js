.pragma library

function t(strings, key) {
    return (strings && strings[key]) ? strings[key] : key;
}

function clamp(v, lo, hi) {
    return Math.max(lo, Math.min(hi, v));
}

function colorFor(percent, warn, high, crit, theme) {
    if (percent === null || percent === undefined || isNaN(percent))
        return theme.muted;
    if (percent >= crit) return theme.red;
    if (percent >= high) return theme.orange;
    if (percent >= warn) return theme.yellow;
    return theme.green;
}

function visiblePercentLimits(provider) {
    return (provider.limits || []).filter(function (l) {
        return !l.hidden && l.hasPercent;
    });
}

function usageOnlyLimits(provider) {
    return (provider.limits || []).filter(function (l) {
        return !l.hidden && !l.hasPercent && (l.hasUsed || l.hasRemaining);
    });
}

function displayPercent(limit, showRemaining) {
    if (showRemaining) {
        if (limit.remaining !== null && limit.remaining !== undefined)
            return clamp(limit.remaining, 0, 100);
        return clamp(100 - limit.percent, 0, 100);
    }
    return clamp(limit.percent, 0, 100);
}

function badgeKey(confidence, source) {
    if (confidence === "live") return "LIVE";
    if (confidence === "local") return "LOCAL";
    if (confidence === "manual") return "MANUAL";
    if (confidence === "estimate") return "ESTIMATE";
    if (source === "auto+manual") return "AUTO+MANUAL";
    if (confidence === "unknown" || !confidence) return "UNAVAILABLE";
    return String(confidence).toUpperCase();
}

function badgeColor(confidence, theme) {
    if (confidence === "live") return theme.green;
    if (confidence === "local") return theme.accent;
    if (confidence === "manual" || confidence === "estimate") return theme.orange;
    return theme.muted;
}

function formatTokens(n) {
    if (n === null || n === undefined) return "—";
    var v = Number(n);
    if (!isFinite(v)) return "—";
    if (Math.abs(v) >= 1e9) return (v / 1e9).toFixed(2) + "B";
    if (Math.abs(v) >= 1e6) return (v / 1e6).toFixed(2) + "M";
    if (Math.abs(v) >= 1e3) return (v / 1e3).toFixed(1) + "K";
    return String(Math.round(v));
}

function formatMoney(value, currency) {
    if (value === null || value === undefined) return "—";
    var cur = (currency || "USD").toUpperCase();
    var v = Number(value);
    if (!isFinite(v)) return "—";
    if (cur === "USD") return "$" + v.toFixed(2);
    return v.toFixed(2) + " " + cur;
}

// Cost buckets that the provider does not report (e.g. Copilot only has monthly data)
// must render as "—", never as a fake $0.00.
function formatCost(value, currency, available) {
    if (available === false) return "—";
    return formatMoney(value, currency);
}

function formatNumber(value, digits) {
    if (value === null || value === undefined || isNaN(value)) return "—";
    return Number(value).toFixed(digits === undefined ? 1 : digits);
}

function formatAmount(limit, value) {
    if (value === null || value === undefined) return "—";
    if (limit.unit === "usd") return formatMoney(value, "USD");
    if (limit.unit === "percent") return Number(value).toFixed(0) + "%";
    if (limit.unit === "tokens") return formatTokens(value);
    return String(Number(value).toFixed(2)) + " " + (limit.unit || "");
}

// The optional tick argument is unused; passing a changing property makes QML
// re-evaluate the binding every refresh tick even when the snapshot is unchanged.
function countdown(iso, strings, tick) {
    if (tick === undefined) tick = 0;
    if (!iso) return "—";
    var target = Date.parse(iso);
    if (isNaN(target)) return "—";
    var s = Math.floor((target - Date.now()) / 1000);
    var pl = strings && strings._lang === "pl";
    if (s <= 0) return t(strings || {}, "now");
    var d = Math.floor(s / 86400);
    var h = Math.floor((s % 86400) / 3600);
    var m = Math.floor((s % 3600) / 60);
    if (d > 0) {
        var dayUnit = pl ? (d === 1 ? "dzień" : "dni") : "d";
        return d + " " + dayUnit + " " + h + (pl ? " godz." : "h");
    }
    if (h > 0) return h + (pl ? " godz. " : "h ") + m + (pl ? " min" : "m");
    if (m > 0) return m + (pl ? " min" : "m");
    return s + (pl ? " s" : "s");
}

function formatDate(iso) {
    if (!iso) return "—";
    var s = String(iso).trim();
    if (/^\d{4}-\d{2}-\d{2}$/.test(s)) return s;
    var d = new Date(s);
    if (isNaN(d.getTime())) return "—";
    var pad = function (n) { return (n < 10 ? "0" : "") + n; };
    // Subscription dates are stored as noon UTC calendar dates; render the UTC
    // calendar day so every timezone shows the same day.
    return d.getUTCFullYear() + "-" + pad(d.getUTCMonth() + 1) + "-" + pad(d.getUTCDate());
}

function formatDateTime(iso) {
    if (!iso) return "—";
    var d = new Date(iso);
    if (isNaN(d.getTime())) return "—";
    var pad = function (n) { return (n < 10 ? "0" : "") + n; };
    return d.getFullYear() + "-" + pad(d.getMonth() + 1) + "-" + pad(d.getDate())
        + " " + pad(d.getHours()) + ":" + pad(d.getMinutes());
}

function formatAgo(iso) {
    if (!iso) return "—";
    var t = Date.parse(iso);
    if (isNaN(t)) return "—";
    var s = Math.floor((Date.now() - t) / 1000);
    if (s < 60) return s + "s";
    if (s < 3600) return Math.floor(s / 60) + "m";
    if (s < 86400) return Math.floor(s / 3600) + "h";
    return Math.floor(s / 86400) + "d";
}

function providerInitial(provider) {
    var n = provider.name || provider.id || "?";
    return n.substring(0, 1).toUpperCase();
}

function providerColor(type, theme) {
    if (type === "opencode-go") return "#16a085";
    if (type === "openrouter") return "#6c5ce7";
    if (type === "antigravity") return "#4285f4";
    if (type === "hermes") return "#e67e22";
    if (type === "github-copilot") return "#57606a";
    if (type === "codex" || type === "openai") return "#10a37f";
    if (type === "claude-code" || type === "anthropic") return "#d97757";
    if (type === "deepseek") return "#4d6bfe";
    if (type === "gemini") return "#9b72cb";
    return theme.accent;
}

function totalTokens(provider) {
    if (!provider.hasTokens) return null;
    return (provider.inputTokens || 0) + (provider.outputTokens || 0);
}

function hasAnyData(provider) {
    return (provider.limits || []).length > 0 || provider.hasBalance || provider.hasCosts || provider.hasTokens;
}

function badgeLabel(confidence, source, strings) {
    if (confidence === "live") return t(strings, "badge_live");
    if (confidence === "local") return t(strings, "badge_local");
    if (confidence === "manual") return t(strings, "badge_manual");
    if (confidence === "estimate") return t(strings, "badge_estimate");
    if (source === "auto+manual") return t(strings, "src_auto_manual");
    return t(strings, "badge_unavailable");
}

// Limit names are translated in i18n/{en,pl}.json; the applet map is generated
// from the same keys by scripts/gen_applet_limitnames.py.
var limitNameKeys = {
    "5-hour limit": "limit5HourLimit",
    "Weekly limit": "limitWeeklyLimit",
    "Monthly allowance": "limitMonthlyAllowance",
    "Daily limit": "limitDailyLimit",
    "Monthly limit": "limitMonthlyLimit",
    "API key spending limit": "limitApiKeySpendingLimit",
    "Monthly budget": "limitMonthlyBudget",
    "AI credits this month": "limitAiCreditsThisMonth",
    "Premium requests this month": "limitPremiumRequestsThisMonth",
    "Opus weekly limit": "limitOpusWeeklyLimit",
    "Sonnet weekly limit": "limitSonnetWeeklyLimit",
    "Extra usage this month": "limitExtraUsageThisMonth",
    "Gemini Models — Weekly limit": "limitGeminiModelsWeekly",
    "Gemini Models — 5-hour limit": "limitGeminiModels5Hour",
    "Claude and GPT models — Weekly limit": "limitClaudeGptWeekly",
    "Claude and GPT models — 5-hour limit": "limitClaudeGpt5Hour"
};

function limitName(name, strings) {
    var key = limitNameKeys[name];
    if (!key || !strings) return name;
    var value = strings[key];
    return (typeof value === "string" && value.length > 0) ? value : name;
}

function isConfigured(provider) {
    if (!provider) return false;
    if (provider.configured === true) return true;
    if (provider.configured === false) return false;
    // Fallback for older cached snapshots.
    return provider.authStatus === "authorized" || provider.authStatus === "unauthorized"
        || provider.authStatus === "expired" || provider.connection === "online"
        || (provider.subscription && provider.subscription.source !== "unavailable" && !!provider.subscription.name);
}

function configuredProviders(list) {
    return (list || []).filter(function (p) { return isConfigured(p); });
}

function shortStatusKey(provider) {
    if (!provider) return "statusUnavailable";
    var auth = provider.authStatus || "";
    var conn = provider.connection || "";
    if (auth === "unauthorized") return "statusLoginRequired";
    if (auth === "expired") return "statusAuthExpired";
    if (auth === "missing_key" || conn === "not_configured") return "statusConfigurationRequired";
    if (conn === "error" || conn === "offline") return "statusOffline";
    if (conn === "online" || conn === "degraded") {
        var hasData = (provider.limits || []).length > 0 || provider.hasTokens === true
            || provider.hasBalance === true || provider.hasCosts === true;
        if (!hasData) return "statusNoData";
        return "statusOk";
    }
    return "statusUnavailable";
}

function shortStatusText(provider, strings) {
    return t(strings, shortStatusKey(provider));
}

function statusColor(provider, theme) {
    var k = shortStatusKey(provider);
    if (k === "statusOk") return theme.green;
    if (k === "statusNoData" || k === "statusConfigurationRequired") return theme.muted;
    if (k === "statusOffline") return theme.red;
    return theme.orange;
}

function statusSeverity(provider) {
    var k = shortStatusKey(provider);
    if (k === "statusOk") return "ok";
    if (k === "statusNoData" || k === "statusConfigurationRequired") return "muted";
    if (k === "statusOffline") return "error";
    return "warn";
}

function providerTypeName(type, providerTypes, strings) {
    var meta = (providerTypes || {})[type] || {};
    return meta.name || type;
}

function providerAuthHint(type, providerTypes) {
    var meta = (providerTypes || {})[type] || {};
    return meta.authHint || meta.description || "";
}

function handleScrollKeys(event, flick) {
    if (!flick) return false;
    var maxY = Math.max(0, flick.contentHeight - flick.height);
    var step = Math.max(40, flick.height * 0.85);
    var y = flick.contentY;
    if (event.key === Qt.Key_PageDown) y += step;
    else if (event.key === Qt.Key_PageUp) y -= step;
    else if (event.modifiers & Qt.ControlModifier) {
        if (event.key === Qt.Key_Down) y += 56;
        else if (event.key === Qt.Key_Up) y -= 56;
        else return false;
    } else if (event.key === Qt.Key_End) y = maxY;
    else if (event.key === Qt.Key_Home) y = 0;
    else return false;
    flick.contentY = Math.max(0, Math.min(maxY, y));
    return true;
}
