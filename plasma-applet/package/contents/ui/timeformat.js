.pragma library

// Formats an ISO 8601 timestamp (UTC with an explicit Z/offset) in the
// system's local timezone. Never slice the UTC string directly.
function formatLocalTime(iso) {
    if (!iso) return "—";
    var d = new Date(iso);
    if (isNaN(d.getTime())) return "—";
    var pad = function (n) { return (n < 10 ? "0" : "") + n; };
    return pad(d.getHours()) + ":" + pad(d.getMinutes());
}

// Formats an ISO 8601 date/timestamp as a local calendar date (YYYY-MM-DD).
// Date-only values are calendar dates already and pass through unchanged.
function formatLocalDate(iso) {
    if (!iso) return "—";
    var s = String(iso).trim();
    if (/^\d{4}-\d{2}-\d{2}$/.test(s)) return s;
    var d = new Date(s);
    if (isNaN(d.getTime())) return "—";
    var pad = function (n) { return (n < 10 ? "0" : "") + n; };
    return d.getFullYear() + "-" + pad(d.getMonth() + 1) + "-" + pad(d.getDate());
}
