#include "providers/providers.h"
#include "providers/helpers.h"

#include <QDate>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QStringList>
#include <algorithm>

namespace aium {

namespace {

struct CostCurrencyTotals {
    double today = 0.0;
    double week = 0.0;
    double month = 0.0;
    QMap<QDate, double> daily;
};

struct CostAccumulator {
    QMap<QString, CostCurrencyTotals> byCurrency;

    void add(const QString &currency, double amount, const QDate &day, const QDate &today)
    {
        const QString cur = currency.trimmed().isEmpty() ? QStringLiteral("USD")
                                                         : currency.trimmed().toUpper();
        CostCurrencyTotals &t = byCurrency[cur];
        t.daily[day] += amount;
        if (day == today)
            t.today += amount;
        if (day >= today.addDays(-6))
            t.week += amount;
        if (day >= QDate(today.year(), today.month(), 1))
            t.month += amount;
    }
};

// Picks the currency with the largest total (ties broken by currency code) and sets the
// scalar snapshot totals from that currency only: amounts in different currencies are never
// summed together. Daily points keep one row per currency and the returned warning is
// non-empty when more than one currency was present.
QString applyCostTotals(const CostAccumulator &acc, ProviderSnapshot &snap,
                        const QString &modelName, const QString &label)
{
    QString primary = QStringLiteral("USD");
    double best = -1.0;
    for (auto it = acc.byCurrency.constBegin(); it != acc.byCurrency.constEnd(); ++it) {
        double sum = 0.0;
        for (double v : it.value().daily)
            sum += v;
        if (sum > best) {
            best = sum;
            primary = it.key();
        }
    }
    const CostCurrencyTotals totals = acc.byCurrency.value(primary);
    snap.hasCosts = true;
    snap.hasCostToday = true;
    snap.hasCostWeek = true;
    snap.costCurrency = primary;
    snap.costToday = totals.today;
    snap.costWeek = totals.week;
    snap.costMonth = totals.month;
    snap.confidence = "live";
    for (auto it = acc.byCurrency.constBegin(); it != acc.byCurrency.constEnd(); ++it) {
        for (auto dit = it.value().daily.constBegin(); dit != it.value().daily.constEnd(); ++dit) {
            DailyPoint dp;
            dp.date = dit.key();
            dp.model = modelName;
            dp.cost = dit.value();
            dp.currency = it.key();
            snap.daily.append(dp);
        }
    }
    std::sort(snap.daily.begin(), snap.daily.end(), [](const DailyPoint &a, const DailyPoint &b) {
        if (a.date != b.date)
            return a.date < b.date;
        if (a.currency != b.currency)
            return a.currency < b.currency;
        return a.model < b.model;
    });
    if (acc.byCurrency.size() > 1) {
        const QString currencies = acc.byCurrency.keys().join(QStringLiteral(", "));
        return QStringLiteral("costs: %1 returned mixed currencies (%2); totals are not summed and show %3 only")
            .arg(label)
            .arg(currencies)
            .arg(primary);
    }
    return {};
}

QString costSummaryDetails(const QString &prefix, const QString &currency,
                           double today, double week, double month)
{
    const auto amount = [&currency](double v) {
        if (currency == QLatin1String("USD"))
            return QStringLiteral("$%1").arg(v, 0, 'f', 2);
        return QStringLiteral("%1 %2").arg(v, 0, 'f', 2).arg(currency);
    };
    return QStringLiteral("%1: %2 today, %3 last 7 days, %4 this month")
        .arg(prefix)
        .arg(amount(today))
        .arg(amount(week))
        .arg(amount(month));
}

} // namespace

// ---------------------------------------------------------------- DeepSeek
Capability DeepSeekProvider::declaredCapabilities() const
{
    Capability c;
    c.balance = true;
    c.subscription = false;
    return c;
}

bool DeepSeekProvider::parseBalance(const QJsonDocument &doc, ProviderSnapshot &snap, QString &error)
{
    if (!doc.isObject()) {
        error = QStringLiteral("invalid JSON response");
        return false;
    }
    const QJsonArray infos = doc.object().value("balance_infos").toArray();
    if (infos.isEmpty()) {
        error = QStringLiteral("balance_infos is empty");
        return false;
    }
    QJsonObject chosen = infos.at(0).toObject();
    for (const auto &v : infos) {
        if (v.toObject().value("currency").toString() == "USD") {
            chosen = v.toObject();
            break;
        }
    }
    snap.hasBalance = true;
    snap.balanceAmount = chosen.value("total_balance").toString().toDouble();
    snap.balanceCurrency = chosen.value("currency").toString("CNY");
    snap.balanceSource = "live";
    const double granted = chosen.value("granted_balance").toString().toDouble();
    const double topped = chosen.value("topped_up_balance").toString().toDouble();
    snap.details.append(QStringLiteral("Balance: %1 %2 (granted %3, topped up %4); API available: %5")
                            .arg(snap.balanceAmount, 0, 'f', 2).arg(snap.balanceCurrency)
                            .arg(granted, 0, 'f', 2).arg(topped, 0, 'f', 2)
                            .arg(doc.object().value("is_available").toBool(true) ? "yes" : "no"));
    snap.confidence = "live";
    return true;
}

void DeepSeekProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
    snap.source = "DeepSeek API /user/balance";
    const QString token = resolveSecret();
    if (token.isEmpty()) {
        snap.authStatus = "missing_key";
        snap.connection = "not_configured";
        snap.error = "DeepSeek API key not configured";
        snap.confidence = "unavailable";
        markUnavailable(snap, "balance", QStringLiteral("DeepSeek API key is not configured"));
        done(snap);
        return;
    }
    const QString base = optionString("baseUrl", "https://api.deepseek.com");
    m_http.get(QUrl(base + "/user/balance"),
               {{"Authorization", "Bearer " + token.toUtf8()}, {"Accept", "application/json"}}, 12000,
               [this, snap, done](const HttpResponse &resp) mutable {
                   if (resp.status == 401) {
                       snap.authStatus = "unauthorized";
                       snap.connection = "error";
                       snap.error = "DeepSeek rejected the API key (HTTP 401)";
                       snap.confidence = "unavailable";
                       markUnavailable(snap, "balance", snap.error);
                   } else if (resp.status == 403) {
                       snap.authStatus = "authorized";
                       snap.connection = "degraded";
                       snap.error = "DeepSeek API key lacks balance access (HTTP 403)";
                       snap.confidence = "unavailable";
                       markUnavailable(snap, "balance", snap.error);
                   } else if (!resp.ok()) {
                       snap.authStatus = "unknown";
                       snap.connection = "error";
                       snap.error = resp.error.isEmpty()
                                        ? QStringLiteral("DeepSeek balance request failed (HTTP %1)").arg(resp.status)
                                        : resp.error;
                       snap.confidence = "unavailable";
                   } else {
                       QString err;
                       if (parseBalance(resp.json, snap, err)) {
                           snap.authStatus = "authorized";
                           snap.connection = "online";
                       } else {
                           snap.authStatus = "authorized";
                           snap.connection = "degraded";
                           snap.error = err;
                           snap.confidence = "unavailable";
                           markUnavailable(snap, "balance", err);
                       }
                   }
                   done(snap);
               });
}

// ---------------------------------------------------------------- OpenAI API
Capability OpenAIProvider::declaredCapabilities() const
{
    Capability c;
    c.cost = true;
    c.subscription = false;
    return c;
}

bool OpenAIProvider::parseCosts(const QJsonDocument &doc, ProviderSnapshot &snap, QString &error,
                                const QDate &today)
{
    if (!doc.isObject()) {
        error = QStringLiteral("invalid JSON response");
        return false;
    }
    const QJsonArray buckets = doc.object().value("data").toArray();
    if (buckets.isEmpty()) {
        error = QStringLiteral("costs response contains no buckets");
        return false;
    }
    CostAccumulator acc;
    for (const auto &bv : buckets) {
        const QJsonObject b = bv.toObject();
        const QDateTime start = parseResetValue(b.value("start_time"));
        // Cost buckets are UTC calendar days (start_time is UTC midnight); keep the UTC date.
        const QDate day = start.isValid() ? start.toUTC().date() : today;
        for (const auto &rv : b.value("results").toArray()) {
            const QJsonObject amount = rv.toObject().value("amount").toObject();
            const QString c = amount.value("currency").toString("usd");
            acc.add(c, amount.value("value").toDouble(), day, today);
        }
    }
    const QString warning = applyCostTotals(acc, snap, "OpenAI API",
                                            QStringLiteral("OpenAI costs"));
    if (!warning.isEmpty())
        snap.unavailable.append(warning);
    snap.details.append(costSummaryDetails(QStringLiteral("Organization API costs"),
                                           snap.costCurrency, snap.costToday, snap.costWeek,
                                           snap.costMonth));
    return true;
}

void OpenAIProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
    snap.source = "OpenAI Organization Costs API";
    const QString token = resolveSecret();
    if (token.isEmpty()) {
        snap.authStatus = "missing_key";
        snap.connection = "not_configured";
        snap.error = "OpenAI Admin API key not configured";
        snap.confidence = "unavailable";
        markUnavailable(snap, "costs", QStringLiteral("OpenAI organization costs require an Admin API key (sk-admin-…); regular API keys have no usage endpoint"));
        done(snap);
        return;
    }
    const QString base = optionString("baseUrl", "https://api.openai.com/v1");
    const qint64 start = QDateTime::currentSecsSinceEpoch() - 31 * 86400;
    const QUrl url(QStringLiteral("%1/organization/costs?start_time=%2&bucket_width=1d&limit=31").arg(base).arg(start));
    m_http.get(url, {{"Authorization", "Bearer " + token.toUtf8()}, {"Accept", "application/json"}}, 15000,
               [this, snap, done](const HttpResponse &resp) mutable {
                   if (resp.status == 401) {
                       snap.authStatus = "unauthorized";
                       snap.connection = "error";
                       snap.error = "OpenAI rejected the API key (HTTP 401)";
                       snap.confidence = "unavailable";
                       markUnavailable(snap, "costs", snap.error);
                   } else if (resp.status == 403) {
                       snap.authStatus = "authorized";
                       snap.connection = "degraded";
                       snap.error = "OpenAI Admin API key with organization read permission is required (HTTP 403)";
                       snap.confidence = "unavailable";
                       markUnavailable(snap, "costs", snap.error);
                   } else if (!resp.ok()) {
                       snap.authStatus = "unknown";
                       snap.connection = "error";
                       snap.error = resp.error.isEmpty()
                                        ? QStringLiteral("OpenAI costs request failed (HTTP %1)").arg(resp.status)
                                        : resp.error;
                       snap.confidence = "unavailable";
                   } else {
                       QString err;
                       if (parseCosts(resp.json, snap, err)) {
                           snap.authStatus = "authorized";
                           snap.connection = "online";
                       } else {
                           snap.authStatus = "authorized";
                           snap.connection = "degraded";
                           snap.error = err;
                           snap.confidence = "unavailable";
                           markUnavailable(snap, "costs", err);
                       }
                   }
                   done(snap);
               });
}

// ---------------------------------------------------------------- Anthropic API
Capability AnthropicProvider::declaredCapabilities() const
{
    Capability c;
    c.cost = true;
    c.subscription = false;
    return c;
}

bool AnthropicProvider::parseCosts(const QJsonDocument &doc, ProviderSnapshot &snap, QString &error,
                                   const QDate &today)
{
    if (!doc.isObject()) {
        error = QStringLiteral("invalid JSON response");
        return false;
    }
    const QJsonArray buckets = doc.object().value("data").toArray();
    if (buckets.isEmpty()) {
        error = QStringLiteral("cost report contains no data buckets");
        return false;
    }
    CostAccumulator acc;
    for (const auto &bv : buckets) {
        const QJsonObject b = bv.toObject();
        const QDateTime start = parseIso(b.value("starting_at").toString());
        // Cost buckets are UTC calendar days; keep the UTC date instead of shifting by local zone.
        const QDate day = start.isValid() ? start.toUTC().date() : today;
        for (const auto &rv : b.value("results").toArray()) {
            const QJsonObject r = rv.toObject();
            double amount = 0;
            if (r.value("amount").isString())
                amount = r.value("amount").toString().toDouble();
            else if (r.value("amount").isDouble())
                amount = r.value("amount").toDouble();
            else if (r.value("amount").isObject())
                amount = r.value("amount").toObject().value("value").toDouble();
            acc.add(r.value("currency").toString("USD"), amount, day, today);
        }
    }
    const QString warning = applyCostTotals(acc, snap, "Anthropic API",
                                            QStringLiteral("Anthropic costs"));
    if (!warning.isEmpty())
        snap.unavailable.append(warning);
    snap.details.append(costSummaryDetails(QStringLiteral("Organization API costs"),
                                           snap.costCurrency, snap.costToday, snap.costWeek,
                                           snap.costMonth));
    return true;
}

void AnthropicProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
    snap.source = "Anthropic Admin Cost Report API";
    const QString token = resolveSecret();
    if (token.isEmpty()) {
        snap.authStatus = "missing_key";
        snap.connection = "not_configured";
        snap.error = "Anthropic Admin API key not configured";
        snap.confidence = "unavailable";
        markUnavailable(snap, "costs", QStringLiteral("Anthropic organization costs require an Admin API key (sk-ant-admin-…); regular API keys have no usage endpoint"));
        done(snap);
        return;
    }
    const QString base = optionString("baseUrl", "https://api.anthropic.com");
    const QString starting = QDateTime::currentDateTimeUtc().addDays(-31).toString(Qt::ISODate);
    const QUrl url(QStringLiteral("%1/v1/organizations/cost_report?starting_at=%2&bucket_width=1d&limit=31").arg(base, starting));
    m_http.get(url,
               {{"x-api-key", token.toUtf8()}, {"anthropic-version", "2026-10-21"}, {"Accept", "application/json"}}, 15000,
               [this, snap, done](const HttpResponse &resp) mutable {
                   if (resp.status == 401) {
                       snap.authStatus = "unauthorized";
                       snap.connection = "error";
                       snap.error = "Anthropic rejected the Admin API key (HTTP 401)";
                       snap.confidence = "unavailable";
                       markUnavailable(snap, "costs", snap.error);
                   } else if (resp.status == 403) {
                       snap.authStatus = "authorized";
                       snap.connection = "degraded";
                       snap.error = "Anthropic Admin API key with org admin permissions is required (HTTP 403)";
                       snap.confidence = "unavailable";
                       markUnavailable(snap, "costs", snap.error);
                   } else if (!resp.ok()) {
                       snap.authStatus = "unknown";
                       snap.connection = "error";
                       snap.error = resp.error.isEmpty()
                                        ? QStringLiteral("Anthropic cost report failed (HTTP %1)").arg(resp.status)
                                        : resp.error;
                       snap.confidence = "unavailable";
                   } else {
                       QString err;
                       if (parseCosts(resp.json, snap, err)) {
                           snap.authStatus = "authorized";
                           snap.connection = "online";
                       } else {
                           snap.authStatus = "authorized";
                           snap.connection = "degraded";
                           snap.error = err;
                           snap.confidence = "unavailable";
                           markUnavailable(snap, "costs", err);
                       }
                   }
                   done(snap);
               });
}

// ---------------------------------------------------------------- Gemini / Google AI Pro
Capability GeminiProvider::declaredCapabilities() const
{
    return Capability{};
}

void GeminiProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
    snap.source = "No public usage API";
    snap.authStatus = "unknown";
    snap.connection = "not_configured";
    snap.confidence = "unavailable";
    snap.error = "Gemini API and Google AI Pro do not expose a public usage/quota endpoint";
    markUnavailable(snap, "usage", QStringLiteral("Gemini API has no public quota/usage endpoint; check AI Studio Usage/Rate limits"));
    markUnavailable(snap, "limits", QStringLiteral("Google AI Pro consumer plan allowance is not available through any official API"));
    markUnavailable(snap, "subscription", QStringLiteral("Plan price/renewal is not exposed; add it manually under Subscriptions"));
    markUnavailable(snap, "balance", QStringLiteral("Prepay credits can only be viewed in Google AI Studio Billing"));
    snap.subscription.source = "unavailable";
    snap.subscription.name = "Google AI Pro / Gemini API";
    snap.subscription.note = "Automated usage is not available; use the Antigravity integration for Google Antigravity quotas";
    snap.details.append(QStringLiteral("Google AI Pro and Gemini API quotas are intentionally not synthesized. Google Antigravity quotas are read by the dedicated Antigravity integration."));
    done(snap);
}

} // namespace aium
