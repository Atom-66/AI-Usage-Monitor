.pragma library

// Language selection for the applet: the application's configured language
// (from the applet payload) wins; Qt.locale() is only the fallback.
function effectiveLanguage(appLanguage, qtLocaleName) {
    var lang = String(appLanguage || "").toLowerCase();
    if (lang === "pl" || lang === "en") return lang;
    return String(qtLocaleName || "").toLowerCase().indexOf("pl") >= 0 ? "pl" : "en";
}

function usedPercent(limit) {
    if (!limit || limit.hasPercent !== true) return null;
    var p = Number(limit.percent);
    if (!isFinite(p)) return null;
    return Math.max(0, Math.min(100, p));
}

function remainingPercent(limit) {
    var used = usedPercent(limit);
    return used === null ? 0 : Math.max(0, Math.min(100, 100 - used));
}

function displayPercent(limit, showRemaining) {
    var used = usedPercent(limit);
    if (used === null) return 0;
    return showRemaining ? remainingPercent(limit) : used;
}

// Panel/tooltip percentage that follows the same used/remaining mode as the popup.
function panelPercent(limit, showRemaining) {
    var used = usedPercent(limit);
    if (used === null) return null;
    var pct = showRemaining ? Math.max(0, Math.min(100, 100 - used)) : used;
    return {
        percent: pct,
        rounded: Math.round(pct),
        text: Math.round(pct) + "%",
        mode: showRemaining ? "remaining" : "used"
    };
}

function panelLabel(limit, showRemaining, lang) {
    var info = panelPercent(limit, showRemaining);
    if (!info) return "";
    var pl = String(lang || "").toLowerCase() === "pl";
    var word;
    if (info.mode === "remaining") word = pl ? "pozostało" : "remaining";
    else word = pl ? "wykorzystano" : "used";
    return info.text + " " + word;
}
