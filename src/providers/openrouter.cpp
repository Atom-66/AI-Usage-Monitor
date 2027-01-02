#include "providers/providers.h"
#include "providers/helpers.h"

#include <QJsonArray>

namespace aium {

Capability OpenRouterProvider::declaredCapabilities() const
{
    Capability c;
    c.balance = true;
    c.cost = true;
    c.usage = true;
    c.remaining = true;
    c.subscription = false;
    c.tokens = false;
    c.models = false;
    c.budgets = true;
    return c;
}

void OpenRouterProvider::parseCredits(const QJsonDocument &doc, ProviderSnapshot &snap, QString &error)
{
    if (!doc.isObject()) {
        error = QStringLiteral("invalid JSON response");
        return;
    }
    const QJsonObject data = doc.object().value("data").toObject();
    if (data.contains("total_credits") || data.contains("total_usage")) {
        const double total = data.value("total_credits").toDouble();
        const double used = data.value("total_usage").toDouble();
        snap.hasBalance = true;
        snap.balanceAmount = qMax(0.0, total - used);
        snap.balanceCurrency = "USD";
        snap.balanceSource = "live";
        snap.details.append(QStringLiteral("Total credits purchased: $%1; total usage: $%2")
                                .arg(total, 0, 'f', 2)
                                .arg(used, 0, 'f', 2));
    } else {
        error = QStringLiteral("credits payload missing total_credits/total_usage");
    }
}

void OpenRouterProvider::parseKey(const QJsonDocument &doc, ProviderSnapshot &snap, QString &error)
{
    if (!doc.isObject()) {
        error = QStringLiteral("invalid JSON response");
        return;
    }
    const QJsonObject data = doc.object().value("data").toObject();
    if (data.isEmpty()) {
        error = QStringLiteral("key payload missing data");
        return;
    }
    const QString label = data.value("label").toString();
    if (!label.isEmpty()) {
        snap.account = label;
        snap.details.append(QStringLiteral("API key label: ") + label);
    }
    const bool hasLimit = data.contains("limit") && data.value("limit").isDouble()
                          && data.value("limit").toDouble() > 0;
    const bool hasRemaining = data.contains("limit_remaining") && data.value("limit_remaining").isDouble();
    const double limit = data.value("limit").toDouble();
    const double remaining = data.value("limit_remaining").toDouble();
    if (hasLimit && hasRemaining) {
        const double used = qMax(0.0, limit - remaining);
        LimitInfo l = quotaLimit("openrouter-key", "API key spending limit", "api_key", "total",
                                 "usd", used, limit, parseIso(data.value("limit_reset").toString()),
                                 "live", "high");
        l.note = data.value("limit_reset").toString().isEmpty()
                     ? QString()
                     : QStringLiteral("resets %1").arg(data.value("limit_reset").toString());
        snap.limits.append(l);
        snap.details.append(QStringLiteral("API key limit: $%1 used of $%2 ($%3 remaining)")
                                .arg(used, 0, 'f', 2).arg(limit, 0, 'f', 2).arg(qMax(0.0, remaining), 0, 'f', 2));
    } else if (data.contains("limit") && data.value("limit").isNull()) {
        snap.details.append(QStringLiteral("API key has no spending cap configured"));
    }

    const double usage = data.value("usage").toDouble();
    const double daily = data.value("usage_daily").toDouble();
    const double weekly = data.value("usage_weekly").toDouble();
    const double monthly = data.value("usage_monthly").toDouble();
    snap.hasCosts = true;
    snap.costCurrency = "USD";
    snap.costToday = daily;
    snap.costWeek = weekly;
    snap.costMonth = monthly;
    snap.details.append(QStringLiteral("API key usage: $%1 total, $%2 today, $%3 this week, $%4 this month")
                            .arg(usage, 0, 'f', 4).arg(daily, 0, 'f', 4)
                            .arg(weekly, 0, 'f', 4).arg(monthly, 0, 'f', 4));

    // Budgets exposed by OpenRouter for this key.
    for (const auto &bv : data.value("budgets").toArray()) {
        const QJsonObject b = bv.toObject();
        const double bLimit = b.value("limit").toDouble(b.value("amount").toDouble(0));
        const double bRemaining = b.value("remaining").toDouble(b.value("remaining_usd").toDouble(0));
        const QString bId = b.value("id").toString(b.value("interval").toString(QStringLiteral("budget")));
        if (bLimit > 0) {
            LimitInfo l = quotaLimit("openrouter-budget-" + bId, b.value("name").toString("OpenRouter budget"),
                                     "budget", b.value("interval").toString("custom"), "usd",
                                     qMax(0.0, bLimit - bRemaining), bLimit, {}, "live", "high");
            snap.limits.append(l);
        }
    }
}

void OpenRouterProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
    snap.source = "OpenRouter API";
    const QString token = resolveSecret();
    if (token.isEmpty()) {
        snap.authStatus = "missing_key";
        snap.connection = "not_configured";
        snap.error = "OpenRouter API key not configured";
        snap.confidence = "unavailable";
        markUnavailable(snap, "balance", QStringLiteral("OpenRouter API key is not configured"));
        done(snap);
        return;
    }
    const QString base = optionString("baseUrl", "https://openrouter.ai/api/v1");
    const QList<QPair<QByteArray, QByteArray>> headers = {
        {"Authorization", "Bearer " + token.toUtf8()}, {"Accept", "application/json"}};
    auto state = std::make_shared<ProviderSnapshot>(snap);
    auto pending = std::make_shared<int>(2);
    auto status = std::make_shared<int>(0);
    auto failMsg = std::make_shared<QString>();

    auto complete = [this, state, pending, status, failMsg, done](const QString &kind, const HttpResponse &resp) {
        if (resp.retryAfterSeconds > state->retryAfterSeconds)
            state->retryAfterSeconds = resp.retryAfterSeconds;
        if (resp.status == 401) {
            *status = resp.status;
            *failMsg = kind + QStringLiteral(": HTTP %1").arg(resp.status);
        } else if (kind == "credits" && (resp.status == 403 || resp.status == 404)) {
            // A regular (non-management) key can read /key but not account-wide /credits.
            state->unavailable.append(QStringLiteral("account balance: management key or owner key required for /credits (HTTP %1)").arg(resp.status));
        } else if (!resp.ok()) {
            if (*status == 0)
                *status = resp.status == 0 ? -1 : resp.status;
            *failMsg = kind + QStringLiteral(": %1").arg(resp.error.isEmpty()
                                                    ? QStringLiteral("HTTP %1").arg(resp.status)
                                                    : resp.error);
        } else {
            QString err;
            if (kind == "credits")
                parseCredits(resp.json, *state, err);
            else
                parseKey(resp.json, *state, err);
            if (!err.isEmpty() && state->unavailable.isEmpty())
                state->unavailable.append(kind + ": " + err);
        }
        *pending -= 1;
        if (*pending > 0)
            return;
        ProviderSnapshot out = *state;
        if (*status == 401) {
            out.authStatus = "unauthorized";
            out.connection = "error";
            out.error = "OpenRouter rejected the API key (HTTP 401)";
            out.confidence = "unavailable";
        } else if (*status == 0) {
            out.authStatus = "authorized";
            out.connection = out.limits.isEmpty() && !out.hasBalance && !out.hasCosts ? "degraded" : "online";
            if (out.connection == "degraded" && !failMsg->isEmpty())
                out.error = *failMsg;
            out.confidence = out.connection == "online" ? "live" : "degraded";
            // A key without credits access still has real key usage/cost data.
            if (out.hasBalance)
                out.details.append(QStringLiteral("Account balance from /credits"));
        } else {
            out.authStatus = *status == 403 ? "authorized" : "unknown";
            out.connection = "degraded";
            out.error = *failMsg;
            out.confidence = "unavailable";
        }
        done(out);
    };

    m_http.get(QUrl(base + "/credits"), headers, 12000,
               [complete](const HttpResponse &r) { complete("credits", r); });
    m_http.get(QUrl(base + "/key"), headers, 12000,
               [complete](const HttpResponse &r) { complete("key", r); });
}

} // namespace aium
