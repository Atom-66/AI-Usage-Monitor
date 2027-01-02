#include "providers/providers.h"
#include "providers/helpers.h"

#include <QJsonArray>
#include <QMap>

namespace aium {

Capability CopilotProvider::declaredCapabilities() const
{
    Capability c;
    c.usage = true;
    c.remaining = false;
    c.reset = false;
    c.subscription = false;
    c.cost = true;
    c.tokens = true;
    c.models = true;
    c.balance = false;
    c.budgets = true;
    return c;
}

namespace {
struct ItemTotals {
    double credits = 0;
    double grossAmount = 0;
    double netAmount = 0;
    qint64 input = 0;
    qint64 output = 0;
    qint64 cacheRead = 0;
    qint64 cacheWrite = 0;
    QMap<QString, ModelUsage> models;
};

ItemTotals collectItems(const QJsonDocument &doc, const QString &currencyLabel)
{
    ItemTotals t;
    const QJsonArray items = doc.object().value("usageItems").toArray();
    for (const auto &v : items) {
        const QJsonObject it = v.toObject();
        const double qty = it.value("grossQuantity").toDouble();
        t.credits += qty;
        t.grossAmount += it.value("grossAmount").toDouble();
        t.netAmount += it.value("netAmount").toDouble();
        const qint64 in = qint64(it.value("tokenInput").toDouble());
        const qint64 out = qint64(it.value("tokenOutput").toDouble());
        const qint64 cr = qint64(it.value("tokenCacheRead").toDouble());
        const qint64 cw = qint64(it.value("tokenCacheWrite").toDouble());
        t.input += in;
        t.output += out;
        t.cacheRead += cr;
        t.cacheWrite += cw;
        const QString model = it.value("model").toString(it.value("sku").toString("Copilot"));
        ModelUsage &m = t.models[model];
        m.model = model;
        m.inputTokens += in;
        m.outputTokens += out;
        m.cost += it.value("grossAmount").toDouble();
        m.currency = currencyLabel;
    }
    return t;
}

void applyTotals(const ItemTotals &t, ProviderSnapshot &snap, const QString &unit)
{
    if (t.models.isEmpty())
        return;
    snap.hasTokens = true;
    snap.inputTokens += t.input;
    snap.outputTokens += t.output;
    snap.cacheReadTokens += t.cacheRead;
    for (const auto &m : t.models)
        snap.models.append(m);
    snap.hasCosts = true;
    // GitHub billing usage is monthly only: today/week are unavailable, not $0.00.
    snap.hasCostToday = false;
    snap.hasCostWeek = false;
    snap.costCurrency = "USD";
    snap.costMonth = t.netAmount;
    snap.details.append(QStringLiteral("GitHub Copilot %1 this month: %2 credits (list value $%3, billed $%4)")
                            .arg(unit)
                            .arg(t.credits, 0, 'f', 2)
                            .arg(t.grossAmount, 0, 'f', 2)
                            .arg(t.netAmount, 0, 'f', 2));
    LimitInfo l;
    l.id = "copilot-monthly-" + unit;
    l.name = unit == "ai-credits" ? QStringLiteral("AI credits this month")
                                  : QStringLiteral("Premium requests this month");
    l.scope = "subscription";
    l.window = "monthly";
    l.unit = unit;
    l.source = "live";
    l.confidence = "high";
    l.hasUsed = true;
    l.used = t.credits;
    l.remaining = 0;
    l.hasRemaining = false;
    l.max = 0;
    l.hasMax = false;
    l.hasPercent = false;
    l.note = QStringLiteral("Allowance maximum is not exposed by the GitHub billing API");
    snap.limits.append(l);
}
} // namespace

void CopilotProvider::parseAiCreditUsage(const QJsonDocument &doc, ProviderSnapshot &snap)
{
    const ItemTotals t = collectItems(doc, "USD");
    applyTotals(t, snap, "ai-credits");
}

void CopilotProvider::parsePremiumUsage(const QJsonDocument &doc, ProviderSnapshot &snap)
{
    const ItemTotals t = collectItems(doc, "USD");
    applyTotals(t, snap, "premium_requests");
}

void CopilotProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
    snap.source = "GitHub Billing API";
    const QString token = resolveSecret();
    if (token.isEmpty()) {
        snap.authStatus = "missing_key";
        snap.connection = "not_configured";
        snap.error = "GitHub token not configured";
        snap.confidence = "unavailable";
        markUnavailable(snap, "usage", QStringLiteral("GitHub token with Plan/billing read access is not configured"));
        done(snap);
        return;
    }
    const QString apiBase = optionString("apiBase", "https://api.github.com");
    const QList<QPair<QByteArray, QByteArray>> headers = {
        {"Authorization", "Bearer " + token.toUtf8()},
        {"Accept", "application/vnd.github+json"},
        {"X-GitHub-Api-Version", "2022-11-28"},
    };
    auto fetchUsage = [this, snap, headers, apiBase, done](QString login) mutable {
        const QUrl url(apiBase + "/users/" + login + "/settings/billing/ai_credit/usage");
        m_http.get(url, headers, 12000, [this, snap, headers, apiBase, login, done](const HttpResponse &resp) mutable {
            if (resp.status == 401) {
                snap.authStatus = "unauthorized";
                snap.connection = "error";
                snap.error = "GitHub rejected the token (HTTP 401)";
                snap.confidence = "unavailable";
                done(snap);
                return;
            }
            if (resp.status == 403 || resp.status == 404) {
                snap.authStatus = "authorized";
                snap.connection = "degraded";
                snap.error = resp.status == 403
                                 ? QStringLiteral("Token lacks permission to read Copilot billing usage (HTTP 403; fine-grained token needs Plan: read)")
                                 : QStringLiteral("Copilot billing usage endpoint not available for this account (HTTP 404)");
                snap.confidence = "unavailable";
                markUnavailable(snap, "usage", snap.error);
                done(snap);
                return;
            }
            if (!resp.ok()) {
                snap.authStatus = "unknown";
                snap.connection = "error";
                snap.error = resp.error.isEmpty()
                                 ? QStringLiteral("GitHub billing request failed (HTTP %1)").arg(resp.status)
                                 : resp.error;
                snap.confidence = "unavailable";
                done(snap);
                return;
            }
            snap.authStatus = "authorized";
            snap.connection = "online";
            snap.confidence = "live";
            snap.account = login;
            parseAiCreditUsage(resp.json, snap);
            const bool hasAiCredits = !snap.models.isEmpty();
            if (hasAiCredits) {
                done(snap);
                return;
            }
            // Older billing plans expose premium_request/usage instead.
            m_http.get(QUrl(apiBase + "/users/" + login + "/settings/billing/premium_request/usage"),
                       headers, 12000, [snap, done](const HttpResponse &r2) mutable {
                           if (r2.ok())
                               parsePremiumUsage(r2.json, snap);
                           if (snap.models.isEmpty())
                               snap.unavailable.append(QStringLiteral("usage: no Copilot usage items reported for the current month"));
                           done(snap);
                       });
        });
    };

    const QString configuredUser = optionString("username");
    if (!configuredUser.isEmpty()) {
        fetchUsage(configuredUser);
        return;
    }
    m_http.get(QUrl(apiBase + "/user"), headers, 12000,
               [this, snap, fetchUsage, done](const HttpResponse &resp) mutable {
                   if (!resp.ok() || !resp.json.isObject()) {
                       if (resp.status == 401) {
                           snap.authStatus = "unauthorized";
                           snap.connection = "error";
                           snap.error = "GitHub rejected the token (HTTP 401)";
                       } else {
                           snap.authStatus = "unknown";
                           snap.connection = "error";
                           snap.error = QStringLiteral("GitHub /user failed (HTTP %1)").arg(resp.status);
                       }
                       snap.confidence = "unavailable";
                       done(snap);
                       return;
                   }
                   const QString login = resp.json.object().value("login").toString();
                   if (login.isEmpty()) {
                       snap.connection = "error";
                       snap.error = "GitHub /user response has no login";
                       done(snap);
                       return;
                   }
                   fetchUsage(login);
               });
}

} // namespace aium
