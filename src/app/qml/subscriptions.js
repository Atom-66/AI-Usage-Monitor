.pragma library

// Shared manual subscription validation and date handling for every editor
// (SubscriptionsView, SettingsView advanced editor, WizardView).

var DATE_RE = /^\d{4}-\d{2}-\d{2}$/;
var PRICE_RE = /^[0-9]+([.,][0-9]+)?$/;
var CURRENCY_RE = /^[A-Za-z]{3}$/;

function trim(v) {
    if (v === undefined || v === null) return "";
    return String(v).trim();
}

function pad2(n) {
    return (n < 10 ? "0" : "") + n;
}

// Strict calendar date check for user-entered YYYY-MM-DD values.
function isValidDateText(text) {
    var s = trim(text);
    if (!DATE_RE.test(s)) return false;
    var y = parseInt(s.substring(0, 4), 10);
    var m = parseInt(s.substring(5, 7), 10);
    var d = parseInt(s.substring(8, 10), 10);
    if (y < 1900 || y > 9999 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    var dt = new Date(Date.UTC(y, m - 1, d));
    return dt.getUTCFullYear() === y && dt.getUTCMonth() === m - 1 && dt.getUTCDate() === d;
}

// Store a calendar date as noon UTC. The UTC calendar day of the stored value is
// always the day the user typed, so the same day is shown in every timezone and
// re-editing never depends on the current local zone.
function toStoredDate(text) {
    var s = trim(text);
    if (s.length === 0 || !isValidDateText(s)) return "";
    return s + "T12:00:00Z";
}

// Convert a stored ISO value back to the YYYY-MM-DD input value (UTC calendar day).
function dateInputFromIso(iso) {
    var s = trim(iso);
    if (s.length === 0) return "";
    if (DATE_RE.test(s)) return s;
    var d = new Date(s);
    if (isNaN(d.getTime())) return "";
    return d.getUTCFullYear() + "-" + pad2(d.getUTCMonth() + 1) + "-" + pad2(d.getUTCDate());
}

function formFromManual(ms) {
    var m = ms || {};
    var hasPrice = m.price !== undefined && m.price !== null && m.price !== "";
    return {
        name: m.name !== undefined && m.name !== null ? String(m.name) : "",
        price: hasPrice ? String(m.price) : "",
        currency: m.currency ? String(m.currency).toUpperCase() : "USD",
        billingPeriod: m.billingPeriod === "yearly" ? "yearly" : "monthly",
        renewsAt: dateInputFromIso(m.renewsAt),
        expiresAt: dateInputFromIso(m.expiresAt),
        status: m.status ? String(m.status) : "active",
        enabled: m.enabled !== undefined ? m.enabled === true : !!m.name
    };
}

// Returns { ok, errors: { field: i18nKey } }. Field keys: price, currency,
// renewsAt, expiresAt, name. Order matters: amount/date errors are reported
// before the name requirement so a bad date is never hidden behind a name error.
function validateManual(form) {
    var f = form || {};
    var name = trim(f.name);
    var priceText = trim(f.price);
    var currency = trim(f.currency).toUpperCase();
    var renews = trim(f.renewsAt);
    var expires = trim(f.expiresAt);
    var hasAny = name.length > 0 || priceText.length > 0 || renews.length > 0 || expires.length > 0;
    var errors = {};

    if (priceText.length > 0) {
        if (!PRICE_RE.test(priceText)) {
            errors.price = "errManualPrice";
        } else {
            var price = Number(priceText.replace(",", "."));
            if (!isFinite(price) || price < 0) errors.price = "errManualPrice";
        }
    }
    if (currency.length > 0 && !CURRENCY_RE.test(currency))
        errors.currency = "errCurrency";
    if (renews.length > 0 && !isValidDateText(renews))
        errors.renewsAt = "errDate";
    if (expires.length > 0 && !isValidDateText(expires))
        errors.expiresAt = "errDate";
    if (!errors.renewsAt && !errors.expiresAt && renews.length === 10 && expires.length === 10 && expires < renews)
        errors.expiresAt = "errDateOrder";
    if (hasAny && name.length === 0)
        errors.name = "errSubscriptionName";

    var ok = true;
    for (var k in errors) { ok = false; break; }
    return { ok: ok, errors: errors };
}

// Validate and normalize a manual subscription form. Returns
// { ok: true, value: <config object> } or { ok: false, errors: {...} }.
function buildManualSubscription(form) {
    var v = validateManual(form);
    if (!v.ok) return { ok: false, errors: v.errors };
    var f = form || {};
    var name = trim(f.name);
    var priceText = trim(f.price);
    var currency = trim(f.currency).toUpperCase();
    if (currency.length === 0) currency = "USD";
    var renews = trim(f.renewsAt);
    var expires = trim(f.expiresAt);
    var hasAny = name.length > 0 || priceText.length > 0 || renews.length > 0 || expires.length > 0;
    var value = {
        name: name,
        currency: currency,
        billingPeriod: f.billingPeriod === "yearly" ? "yearly" : "monthly",
        renewsAt: toStoredDate(renews),
        expiresAt: toStoredDate(expires),
        status: f.status ? String(f.status) : "active",
        enabled: hasAny ? f.enabled !== false : false
    };
    if (priceText.length > 0) value.price = Number(priceText.replace(",", "."));
    return { ok: true, value: value, errors: {} };
}

// First localized error text (used by views with a single status label).
function firstError(errors, t) {
    var order = ["price", "currency", "renewsAt", "expiresAt", "name"];
    for (var i = 0; i < order.length; ++i) {
        var key = order[i];
        if (errors && errors[key]) return t(errors[key]);
    }
    return "";
}
