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
