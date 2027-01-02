#include "core/model.h"

#include <QJsonDocument>
#include <QLocale>
#include <QRegularExpression>
#include <QTimeZone>
#include <cmath>

namespace aium {

namespace {
void putNumber(QJsonObject &o, const QString &k, double v, bool has)
{
    if (has && std::isfinite(v))
        o.insert(k, v);
    else
        o.insert(k, QJsonValue::Null);
}

QJsonObject capabilityJson(const Capability &c)
{
    return QJsonObject{{"usage", c.usage}, {"remaining", c.remaining}, {"reset", c.reset},
                       {"subscription", c.subscription}, {"cost", c.cost},
                       {"balance", c.balance}, {"tokens", c.tokens}, {"models", c.models},
                       {"budgets", c.budgets}};
}
} // namespace

QJsonObject Capability::toJson() const { return capabilityJson(*this); }

Capability Capability::fromJson(const QJsonObject &o)
{
    Capability c;
    c.usage = o.value("usage").toBool();
    c.remaining = o.value("remaining").toBool();
    c.reset = o.value("reset").toBool();
    c.subscription = o.value("subscription").toBool();
    c.cost = o.value("cost").toBool();
    c.balance = o.value("balance").toBool();
    c.tokens = o.value("tokens").toBool();
    c.models = o.value("models").toBool();
    c.budgets = o.value("budgets").toBool();
    return c;
}

QJsonObject LimitInfo::toJson() const
{
    QJsonObject o{{"id", id}, {"name", name}, {"scope", scope}, {"window", window},
                  {"unit", unit}, {"source", source}, {"confidence", confidence},
                  {"hasUsed", hasUsed}, {"hasRemaining", hasRemaining}, {"hasMax", hasMax},
                  {"hasPercent", hasPercent}, {"hidden", hidden}, {"note", note}};
    putNumber(o, "used", used, hasUsed);
    putNumber(o, "remaining", remaining, hasRemaining);
    putNumber(o, "max", max, hasMax);
    putNumber(o, "percent", percent, hasPercent);
    o.insert("resetsAt", resetsAt.isValid() ? resetsAt.toUTC().toString(Qt::ISODate) : QString());
    return o;
}

LimitInfo LimitInfo::fromJson(const QJsonObject &o)
{
    LimitInfo l;
    l.id = o.value("id").toString();
    l.name = o.value("name").toString();
    l.scope = o.value("scope").toString();
    l.window = o.value("window").toString();
    l.unit = o.value("unit").toString();
    l.source = o.value("source").toString();
    l.confidence = o.value("confidence").toString();
    l.hasUsed = o.value("hasUsed").toBool();
    l.hasRemaining = o.value("hasRemaining").toBool();
    l.hasMax = o.value("hasMax").toBool();
    l.hasPercent = o.value("hasPercent").toBool();
    l.hidden = o.value("hidden").toBool();
    l.note = o.value("note").toString();
    l.used = o.value("used").toDouble();
    l.remaining = o.value("remaining").toDouble();
    l.max = o.value("max").toDouble();
    l.percent = o.value("percent").toDouble();
    l.resetsAt = parseIso(o.value("resetsAt").toString());
    return l;
}

QJsonObject ModelUsage::toJson() const
{
    return {{"model", model}, {"inputTokens", inputTokens}, {"outputTokens", outputTokens},
            {"requests", requests}, {"cost", cost}, {"currency", currency}};
}

ModelUsage ModelUsage::fromJson(const QJsonObject &o)
{
    ModelUsage m;
    m.model = o.value("model").toString();
    m.inputTokens = qint64(o.value("inputTokens").toDouble());
    m.outputTokens = qint64(o.value("outputTokens").toDouble());
    m.requests = qint64(o.value("requests").toDouble());
    m.cost = o.value("cost").toDouble();
    m.currency = o.value("currency").toString();
    return m;
}

QJsonObject DailyPoint::toJson() const
{
    return {{"date", date.toString(Qt::ISODate)}, {"model", model},
            {"inputTokens", inputTokens}, {"outputTokens", outputTokens},
            {"requests", requests}, {"cost", cost}, {"currency", currency}};
}

DailyPoint DailyPoint::fromJson(const QJsonObject &o)
{
    DailyPoint d;
    d.date = QDate::fromString(o.value("date").toString(), Qt::ISODate);
    d.model = o.value("model").toString();
    d.inputTokens = qint64(o.value("inputTokens").toDouble());
    d.outputTokens = qint64(o.value("outputTokens").toDouble());
    d.requests = qint64(o.value("requests").toDouble());
    d.cost = o.value("cost").toDouble();
    d.currency = o.value("currency").toString();
    return d;
}

QJsonObject SubscriptionInfo::toJson() const
{
    QJsonObject o{{"name", name}, {"status", status}, {"hasPrice", hasPrice},
                  {"currency", currency}, {"billingPeriod", billingPeriod},
                  {"source", source}, {"note", note}};
    putNumber(o, "price", price, hasPrice);
    o.insert("renewsAt", renewsAt.isValid() ? renewsAt.toUTC().toString(Qt::ISODate) : QString());
    o.insert("expiresAt", expiresAt.isValid() ? expiresAt.toUTC().toString(Qt::ISODate) : QString());
    return o;
}

SubscriptionInfo SubscriptionInfo::fromJson(const QJsonObject &o)
{
    SubscriptionInfo s;
    s.name = o.value("name").toString();
    s.status = o.value("status").toString("unknown");
    s.hasPrice = o.value("hasPrice").toBool();
    s.price = o.value("price").toDouble();
    s.currency = o.value("currency").toString("USD");
    s.billingPeriod = o.value("billingPeriod").toString("monthly");
    s.renewsAt = parseIso(o.value("renewsAt").toString());
    s.expiresAt = parseIso(o.value("expiresAt").toString());
    s.source = o.value("source").toString("unavailable");
    s.note = o.value("note").toString();
    return s;
}

QJsonObject ProviderSnapshot::toJson() const
{
    QJsonObject o;
    o.insert("id", id);
    o.insert("type", type);
    o.insert("name", name);
    o.insert("icon", icon);
    o.insert("account", account);
    o.insert("plan", plan);
    o.insert("authStatus", authStatus);
    o.insert("connection", connection);
    o.insert("error", error);
    o.insert("updatedAt", updatedAt.isValid() ? updatedAt.toUTC().toString(Qt::ISODate) : QString());
    o.insert("lastSuccessAt", lastSuccessAt.isValid() ? lastSuccessAt.toUTC().toString(Qt::ISODate) : QString());
    o.insert("source", source);
    o.insert("confidence", confidence);
    o.insert("configured", configured);
    o.insert("subscription", subscription.toJson());
    QJsonArray ls;
    for (const auto &l : limits)
        ls.append(l.toJson());
    o.insert("limits", ls);
    QJsonArray ms;
    for (const auto &m : models)
        ms.append(m.toJson());
    o.insert("models", ms);
    QJsonArray ds;
    for (const auto &d : daily)
        ds.append(d.toJson());
    o.insert("daily", ds);
    QJsonArray un;
    for (const auto &u : unavailable)
        un.append(u);
    o.insert("unavailable", un);
    QJsonArray de;
    for (const auto &d : details)
        de.append(d);
    o.insert("details", de);
    o.insert("extras", extras);
    o.insert("capabilities", capabilities.toJson());

    o.insert("hasBalance", hasBalance);
    putNumber(o, "balanceAmount", balanceAmount, hasBalance);
    o.insert("balanceCurrency", balanceCurrency);
    o.insert("balanceSource", balanceSource);

    o.insert("hasCosts", hasCosts);
    o.insert("hasCostToday", hasCosts && hasCostToday);
    o.insert("hasCostWeek", hasCosts && hasCostWeek);
    o.insert("costToday", hasCosts && hasCostToday ? QJsonValue(costToday) : QJsonValue::Null);
    o.insert("costWeek", hasCosts && hasCostWeek ? QJsonValue(costWeek) : QJsonValue::Null);
    o.insert("costMonth", hasCosts ? QJsonValue(costMonth) : QJsonValue::Null);
    o.insert("costCurrency", costCurrency);

    o.insert("hasTokens", hasTokens);
    o.insert("inputTokens", hasTokens ? QJsonValue(inputTokens) : QJsonValue::Null);
    o.insert("outputTokens", hasTokens ? QJsonValue(outputTokens) : QJsonValue::Null);
    o.insert("cacheReadTokens", hasTokens ? QJsonValue(cacheReadTokens) : QJsonValue::Null);
    o.insert("cacheCreationTokens", hasTokens ? QJsonValue(cacheCreationTokens) : QJsonValue::Null);
    o.insert("reasoningTokens", hasTokens ? QJsonValue(reasoningTokens) : QJsonValue::Null);
    o.insert("requests", hasTokens ? QJsonValue(requests) : QJsonValue::Null);
    return o;
}

ProviderSnapshot ProviderSnapshot::fromJson(const QJsonObject &o)
{
    ProviderSnapshot s;
    s.id = o.value("id").toString();
    s.type = o.value("type").toString();
    s.name = o.value("name").toString();
    s.icon = o.value("icon").toString();
    s.account = o.value("account").toString();
    s.plan = o.value("plan").toString();
    s.authStatus = o.value("authStatus").toString("unknown");
    s.connection = o.value("connection").toString("offline");
    s.error = o.value("error").toString();
    s.updatedAt = parseIso(o.value("updatedAt").toString());
    s.lastSuccessAt = parseIso(o.value("lastSuccessAt").toString());
    s.source = o.value("source").toString();
    s.confidence = o.value("confidence").toString("unknown");
    s.configured = o.value("configured").toBool();
    s.subscription = SubscriptionInfo::fromJson(o.value("subscription").toObject());
    for (const auto &v : o.value("limits").toArray())
        s.limits.append(LimitInfo::fromJson(v.toObject()));
    for (const auto &v : o.value("models").toArray())
        s.models.append(ModelUsage::fromJson(v.toObject()));
    for (const auto &v : o.value("daily").toArray())
        s.daily.append(DailyPoint::fromJson(v.toObject()));
    for (const auto &v : o.value("unavailable").toArray())
        s.unavailable.append(v.toString());
    for (const auto &v : o.value("details").toArray())
        s.details.append(v.toString());
    s.extras = o.value("extras").toObject();
    s.capabilities = Capability::fromJson(o.value("capabilities").toObject());
    s.hasBalance = o.value("hasBalance").toBool();
    s.balanceAmount = o.value("balanceAmount").toDouble();
    s.balanceCurrency = o.value("balanceCurrency").toString("USD");
    s.balanceSource = o.value("balanceSource").toString();
    s.hasCosts = o.value("hasCosts").toBool();
    s.hasCostToday = s.hasCosts && o.value("hasCostToday").toBool(true)
                     && !o.value("costToday").isNull();
    s.hasCostWeek = s.hasCosts && o.value("hasCostWeek").toBool(true)
                    && !o.value("costWeek").isNull();
    s.costToday = s.hasCostToday ? o.value("costToday").toDouble() : 0.0;
    s.costWeek = s.hasCostWeek ? o.value("costWeek").toDouble() : 0.0;
    s.costMonth = o.value("costMonth").toDouble();
    s.costCurrency = o.value("costCurrency").toString("USD");
    s.hasTokens = o.value("hasTokens").toBool();
    s.inputTokens = qint64(o.value("inputTokens").toDouble());
    s.outputTokens = qint64(o.value("outputTokens").toDouble());
    s.cacheReadTokens = qint64(o.value("cacheReadTokens").toDouble());
    s.cacheCreationTokens = qint64(o.value("cacheCreationTokens").toDouble());
    s.reasoningTokens = qint64(o.value("reasoningTokens").toDouble());
    s.requests = qint64(o.value("requests").toDouble());
    return s;
}

QJsonObject ProviderConfig::toJson() const
{
    QJsonObject o{{"id", id}, {"type", type}, {"name", name}, {"icon", icon},
                  {"accountLabel", accountLabel}, {"secretKey", secretKey},
                  {"enabled", enabled}, {"useEnvironment", useEnvironment}, {"envVar", envVar},
                  {"options", options}, {"manualSubscription", manualSubscription},
                  {"refreshSeconds", refreshSeconds}, {"notifications", notifications},
                  {"monthlyBudget", monthlyBudget}, {"budgetCurrency", budgetCurrency},
                  {"lowBalanceThreshold", lowBalanceThreshold}, {"order", order}};
    QJsonArray hidden;
    for (const auto &h : hiddenLimits)
        hidden.append(h);
    o.insert("hiddenLimits", hidden);
    return o;
}

ProviderConfig ProviderConfig::fromJson(const QJsonObject &o)
{
    ProviderConfig c;
    c.id = o.value("id").toString();
    c.type = o.value("type").toString();
    c.name = o.value("name").toString();
    c.icon = o.value("icon").toString();
    c.accountLabel = o.value("accountLabel").toString();
    c.secretKey = o.value("secretKey").toString();
    c.enabled = o.value("enabled").toBool(true);
    c.useEnvironment = o.value("useEnvironment").toBool();
    c.envVar = o.value("envVar").toString();
    c.options = o.value("options").toObject();
    c.manualSubscription = o.value("manualSubscription").toObject();
    c.refreshSeconds = o.value("refreshSeconds").toDouble();
    c.notifications = o.value("notifications").toObject();
    c.monthlyBudget = o.value("monthlyBudget").toDouble();
    c.budgetCurrency = o.value("budgetCurrency").toString("USD");
    c.lowBalanceThreshold = o.value("lowBalanceThreshold").toDouble();
    for (const auto &v : o.value("hiddenLimits").toArray())
        c.hiddenLimits.insert(v.toString());
    c.order = o.value("order").toInt();
    return c;
}

QJsonObject AppSettings::toJson() const
{
    QJsonObject o{{"language", language}, {"refreshSeconds", refreshSeconds},
                  {"historyRetentionDays", historyRetentionDays},
                  {"notificationsEnabled", notificationsEnabled},
                  {"showRemaining", showRemaining},
                  {"showPercentInPanel", showPercentInPanel},
                  {"panelProviderId", panelProviderId}, {"panelLimitId", panelLimitId},
                  {"warnThreshold", warnThreshold}, {"highThreshold", highThreshold},
                  {"criticalThreshold", criticalThreshold}, {"autostart", autostart},
                  {"onboardingComplete", onboardingComplete}, {"theme", theme}};
    QJsonObject rates;
    for (auto it = exchangeRates.begin(); it != exchangeRates.end(); ++it)
        rates.insert(it.key(), it.value());
    o.insert("exchangeRates", rates);
    QJsonArray ps;
    for (const auto &p : providers)
        ps.append(p.toJson());
    o.insert("providers", ps);
    return o;
}

AppSettings AppSettings::fromJson(const QJsonObject &o)
{
    AppSettings s;
    s.language = o.value("language").toString("en");
    s.refreshSeconds = o.value("refreshSeconds").toInt(300);
    s.historyRetentionDays = o.value("historyRetentionDays").toInt(90);
    s.notificationsEnabled = o.value("notificationsEnabled").toBool(true);
    s.showRemaining = o.value("showRemaining").toBool(false);
    s.showPercentInPanel = o.value("showPercentInPanel").toBool(false);
    s.panelProviderId = o.value("panelProviderId").toString();
    s.panelLimitId = o.value("panelLimitId").toString();
    s.warnThreshold = o.value("warnThreshold").toInt(60);
    s.highThreshold = o.value("highThreshold").toInt(80);
    s.criticalThreshold = o.value("criticalThreshold").toInt(95);
    s.autostart = o.value("autostart").toBool(false);
    s.onboardingComplete = o.value("onboardingComplete").toBool(false);
    s.theme = o.value("theme").toString("system");
    const auto rates = o.value("exchangeRates").toObject();
    for (auto it = rates.begin(); it != rates.end(); ++it)
        s.exchangeRates.insert(it.key(), it.value().toDouble());
    for (const auto &v : o.value("providers").toArray())
        s.providers.append(ProviderConfig::fromJson(v.toObject()));
    return s;
}

AppSettings AppSettings::withDefaults(QStringList *warnings) const
{
    AppSettings s = *this;
    const auto warn = [warnings](const QString &message) {
        if (warnings)
            warnings->append(message);
    };
    if (s.refreshSeconds < 30 || s.refreshSeconds > 86400) {
        warn(QStringLiteral("refreshSeconds %1 out of range 30..86400, using 300")
                 .arg(s.refreshSeconds));
        s.refreshSeconds = 300;
    }
    if (s.historyRetentionDays < 1 || s.historyRetentionDays > 3650) {
        warn(QStringLiteral("historyRetentionDays %1 out of range 1..3650, using 90")
                 .arg(s.historyRetentionDays));
        s.historyRetentionDays = 90;
    }
    const auto thresholdsValid = [](int w, int h, int c) {
        return w > 0 && h > w && c > h && c <= 100;
    };
    if (!thresholdsValid(s.warnThreshold, s.highThreshold, s.criticalThreshold)) {
        warn(QStringLiteral("thresholds %1/%2/%3 violate 0 < warn < high < critical <= 100, using safe values")
                 .arg(s.warnThreshold).arg(s.highThreshold).arg(s.criticalThreshold));
        if (s.warnThreshold <= 0 || s.warnThreshold >= 100 || s.warnThreshold >= s.highThreshold)
            s.warnThreshold = 60;
        if (s.highThreshold <= s.warnThreshold || s.highThreshold >= 100
            || s.highThreshold >= s.criticalThreshold)
            s.highThreshold = 80;
        if (s.criticalThreshold <= s.highThreshold || s.criticalThreshold > 100)
            s.criticalThreshold = 95;
        if (!thresholdsValid(s.warnThreshold, s.highThreshold, s.criticalThreshold)) {
            s.warnThreshold = 60;
            s.highThreshold = 80;
            s.criticalThreshold = 95;
        }
    }
    if (s.language != "pl" && s.language != "en") {
        warn(QStringLiteral("unsupported language %1, using en").arg(s.language));
        s.language = "en";
    }
    for (auto it = s.exchangeRates.begin(); it != s.exchangeRates.end();) {
        if (!std::isfinite(it.value()) || it.value() < 0) {
            warn(QStringLiteral("exchangeRates[%1]=%2 is negative or not finite, removed")
                     .arg(it.key()).arg(it.value()));
            it = s.exchangeRates.erase(it);
        } else {
            ++it;
        }
    }
    for (auto &p : s.providers) {
        const QString id = p.id.isEmpty() ? p.type : p.id;
        if (!std::isfinite(p.monthlyBudget) || p.monthlyBudget < 0) {
            warn(QStringLiteral("provider %1 monthlyBudget %2 must be >= 0, using 0")
                     .arg(id).arg(p.monthlyBudget));
            p.monthlyBudget = 0;
        }
        if (!std::isfinite(p.lowBalanceThreshold) || p.lowBalanceThreshold < 0) {
            warn(QStringLiteral("provider %1 lowBalanceThreshold %2 must be >= 0, using 0")
                     .arg(id).arg(p.lowBalanceThreshold));
            p.lowBalanceThreshold = 0;
        }
        if (p.refreshSeconds != 0
            && (!std::isfinite(p.refreshSeconds) || p.refreshSeconds < 30 || p.refreshSeconds > 86400)) {
            warn(QStringLiteral("provider %1 refreshSeconds %2 out of range 30..86400 (0 = global), using 0")
                     .arg(id).arg(p.refreshSeconds));
            p.refreshSeconds = 0;
        }
    }
    return s;
}

bool AppSettings::validate(QString *error) const
{
    const auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    if (refreshSeconds < 30 || refreshSeconds > 86400)
        return fail(QStringLiteral("refreshSeconds must be between 30 and 86400 (got %1)")
                        .arg(refreshSeconds));
    if (historyRetentionDays < 1 || historyRetentionDays > 3650)
        return fail(QStringLiteral("historyRetentionDays must be between 1 and 3650 (got %1)")
                        .arg(historyRetentionDays));
    if (!(warnThreshold > 0 && highThreshold > warnThreshold
          && criticalThreshold > highThreshold && criticalThreshold <= 100))
        return fail(QStringLiteral("thresholds must satisfy 0 < warn < high < critical <= 100 (got %1/%2/%3)")
                        .arg(warnThreshold).arg(highThreshold).arg(criticalThreshold));
    if (language != "en" && language != "pl")
        return fail(QStringLiteral("language must be en or pl (got %1)").arg(language));
    for (auto it = exchangeRates.constBegin(); it != exchangeRates.constEnd(); ++it) {
        if (!std::isfinite(it.value()) || it.value() < 0)
            return fail(QStringLiteral("exchangeRates[%1] must be a non-negative number (got %2)")
                            .arg(it.key()).arg(it.value()));
    }
    for (const auto &p : providers) {
        const QString id = p.id.isEmpty() ? p.type : p.id;
        if (!std::isfinite(p.monthlyBudget) || p.monthlyBudget < 0)
            return fail(QStringLiteral("provider %1 monthlyBudget must be >= 0 (got %2)")
                            .arg(id).arg(p.monthlyBudget));
        if (!std::isfinite(p.lowBalanceThreshold) || p.lowBalanceThreshold < 0)
            return fail(QStringLiteral("provider %1 lowBalanceThreshold must be >= 0 (got %2)")
                            .arg(id).arg(p.lowBalanceThreshold));
        if (p.refreshSeconds != 0
            && (!std::isfinite(p.refreshSeconds) || p.refreshSeconds < 30 || p.refreshSeconds > 86400))
            return fail(QStringLiteral("provider %1 refreshSeconds must be 0 or between 30 and 86400 (got %2)")
                            .arg(id).arg(p.refreshSeconds));
        const auto percent = [](const QJsonValue &v, double fallback, bool *ok) {
            if (v.isUndefined() || v.isNull()) {
                *ok = true;
                return fallback;
            }
            if (!v.isDouble()) {
                *ok = false;
                return fallback;
            }
            const double d = v.toDouble();
            if (!std::isfinite(d) || d < 0 || d > 100) {
                *ok = false;
                return fallback;
            }
            *ok = true;
            return d;
        };
        bool notifOk = true;
        const QJsonObject n = p.notifications;
        const double nw = percent(n.value("warnPercent"), 80.0, &notifOk);
        if (!notifOk)
            return fail(QStringLiteral("provider %1 notifications warnPercent must be between 0 and 100").arg(id));
        const double nc = percent(n.value("criticalPercent"), 95.0, &notifOk);
        if (!notifOk)
            return fail(QStringLiteral("provider %1 notifications criticalPercent must be between 0 and 100").arg(id));
        percent(n.value("budgetPercent"), 80.0, &notifOk);
        if (!notifOk)
            return fail(QStringLiteral("provider %1 notifications budgetPercent must be between 0 and 100").arg(id));
        if (!(nw < nc))
            return fail(QStringLiteral("provider %1 notifications require warnPercent < criticalPercent (got %2/%3)")
                            .arg(id).arg(nw).arg(nc));
        if (p.budgetCurrency.size() != 3)
            return fail(QStringLiteral("provider %1 budgetCurrency must be a 3-letter code (got %2)")
                            .arg(id).arg(p.budgetCurrency));
        const QJsonObject ms = p.manualSubscription;
        if (ms.contains("price") && !ms.value("price").isNull()) {
            const QJsonValue pv = ms.value("price");
            if (!pv.isDouble() || !std::isfinite(pv.toDouble()) || pv.toDouble() < 0)
                return fail(QStringLiteral("provider %1 manualSubscription price must be a non-negative number").arg(id));
        }
        if (ms.contains("currency") && ms.value("currency").toString("USD").size() != 3)
            return fail(QStringLiteral("provider %1 manualSubscription currency must be a 3-letter code").arg(id));
        QString dateError;
        QDateTime renews;
        QDateTime expires;
        for (const QString &key : {QStringLiteral("renewsAt"), QStringLiteral("expiresAt")}) {
            if (!ms.contains(key))
                continue;
            const QString raw = ms.value(key).toString().trimmed();
            if (raw.isEmpty())
                continue;
            const QDateTime dt = parseIso(raw);
            if (!dt.isValid()) {
                dateError = QStringLiteral("provider %1 manualSubscription %2 must be a valid date (got %3)")
                                .arg(id, key, raw);
                break;
            }
            if (key == QLatin1String("renewsAt"))
                renews = dt;
            else
                expires = dt;
        }
        if (!dateError.isEmpty())
            return fail(dateError);
        if (renews.isValid() && expires.isValid() && expires < renews)
            return fail(QStringLiteral("provider %1 manualSubscription expiresAt cannot be before renewsAt").arg(id));
    }
    return true;
}

QJsonObject HistoryStats::toJson() const { return {}; }

QString nowIso()
{
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
}

QDateTime parseIso(const QString &s)
{
    const QString trimmed = s.trimmed();
    if (trimmed.isEmpty())
        return {};
    // Calendar dates (YYYY-MM-DD) are stored as noon UTC so the same calendar day is
    // shown in every timezone and re-editing never shifts the day.
    static const QRegularExpression dateOnly(QStringLiteral("^\\d{4}-\\d{2}-\\d{2}$"));
    if (dateOnly.match(trimmed).hasMatch()) {
        const QDate d = QDate::fromString(trimmed, Qt::ISODate);
        if (!d.isValid())
            return {};
        return QDateTime(d, QTime(12, 0), QTimeZone::utc());
    }
    QDateTime dt = QDateTime::fromString(trimmed, Qt::ISODateWithMs);
    if (!dt.isValid())
        dt = QDateTime::fromString(trimmed, Qt::ISODate);
    if (!dt.isValid())
        return {};
    if (dt.timeSpec() == Qt::LocalTime) {
        // Naive ISO has no offset: rebuild the same wall-clock components in the system
        // zone so the local->UTC conversion actually shifts the instant.
        const QDateTime local(dt.date(), dt.time(), QTimeZone::systemTimeZone());
        return local.isValid() ? local.toUTC() : QDateTime();
    }
    return dt.toUTC();
}

QString colorForPercent(double percent, int warnAt, int highAt, int criticalAt)
{
    if (!std::isfinite(percent))
        return "muted";
    if (percent >= criticalAt)
        return "red";
    if (percent >= highAt)
        return "orange";
    if (percent >= warnAt)
        return "yellow";
    return "green";
}

QString formatDuration(qint64 seconds)
{
    if (seconds <= 0)
        return QStringLiteral("now");
    const qint64 days = seconds / 86400;
    const qint64 hours = (seconds % 86400) / 3600;
    const qint64 mins = (seconds % 3600) / 60;
    if (days > 0)
        return QStringLiteral("%1d %2h").arg(days).arg(hours);
    if (hours > 0)
        return QStringLiteral("%1h %2m").arg(hours).arg(mins);
    if (mins > 0)
        return QStringLiteral("%1m").arg(mins);
    return QStringLiteral("%1s").arg(seconds);
}

QString limitDisplayName(const LimitInfo &l)
{
    return l.name.isEmpty() ? l.id : l.name;
}

} // namespace aium
