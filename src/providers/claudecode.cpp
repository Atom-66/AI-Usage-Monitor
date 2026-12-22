#include "providers/providers.h"
#include "providers/helpers.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace aium {

Capability ClaudeCodeProvider::declaredCapabilities() const
{
    Capability c;
    c.usage = true;
    c.remaining = true;
    c.reset = true;
    c.subscription = true;
    c.cost = true;
    c.tokens = true;
    c.models = true;
    c.balance = false;
    return c;
}

namespace {
void addClaudeWindow(const QJsonObject &root, const QString &key, const QString &name,
                     const QString &window, const QString &idSuffix, bool modelScoped,
                     ProviderSnapshot &snap)
{
    const QJsonObject w = root.value(key).toObject();
    if (w.isEmpty() || !w.contains("utilization"))
        return;
    double used = w.value("utilization").toDouble();
    if (used <= 1.0 && used >= 0.0)
        used *= 100.0;
    LimitInfo l = percentLimit("claude-" + idSuffix, name,
                               modelScoped ? "model" : "subscription", window, used,
                               parseIso(w.value("resets_at").toString()), "Claude OAuth usage API", "high");
    if (modelScoped) {
        l.scope = "subscription";
        l.note = "Model-specific weekly limit";
    }
    snap.limits.append(l);
}

void readClaudeProjects(const QString &dir, ProviderSnapshot &snap, QString &note)
{
    if (!QDir(dir).exists()) {
        note = QStringLiteral("no Claude Code project logs found at %1").arg(dir);
        return;
    }
    QMap<QString, ModelUsage> models;
    QMap<QDate, DailyPoint> daily;
    qint64 totalIn = 0, totalOut = 0, totalCache = 0;
    QDirIterator it(dir, {"*.jsonl"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile f(it.next());
        if (!f.open(QIODevice::ReadOnly))
            continue;
        while (!f.atEnd()) {
            const QJsonDocument doc = QJsonDocument::fromJson(f.readLine().trimmed());
            if (!doc.isObject())
                continue;
            const QJsonObject o = doc.object();
            const QJsonObject msg = o.value("message").toObject();
            const QJsonObject usage = msg.value("usage").toObject();
            if (usage.isEmpty())
                continue;
            const qint64 in = qint64(usage.value("input_tokens").toDouble());
            const qint64 out = qint64(usage.value("output_tokens").toDouble());
            const qint64 cache = qint64(usage.value("cache_read_input_tokens").toDouble());
            if (in + out + cache <= 0)
                continue;
            const QString model = msg.value("model").toString("claude");
            ModelUsage &m = models[model];
            m.model = model;
            m.inputTokens += in;
            m.outputTokens += out;
            m.requests += 1;
            totalIn += in;
            totalOut += out;
            totalCache += cache;
            const QDateTime ts = parseIso(o.value("timestamp").toString());
            const QDate day = ts.isValid() ? ts.toLocalTime().date() : QFileInfo(f).lastModified().date();
            DailyPoint &d = daily[day];
            d.date = day;
            d.model = model;
            d.inputTokens += in;
            d.outputTokens += out;
            d.requests += 1;
        }
    }
    if (models.isEmpty()) {
        note = QStringLiteral("no token usage in Claude Code project logs");
        return;
    }
    snap.hasTokens = true;
    snap.inputTokens = totalIn;
    snap.outputTokens = totalOut;
    snap.cacheReadTokens = totalCache;
    for (const auto &m : models) {
        snap.models.append(m);
        snap.requests += m.requests;
    }
    for (const auto &d : daily)
        snap.daily.append(d);
    snap.details.append(QStringLiteral("Local Claude Code logs: %1 input / %2 output tokens (medium confidence)")
                            .arg(totalIn).arg(totalOut));
}
} // namespace

void ClaudeCodeProvider::parseUsagePayload(const QJsonDocument &doc, ProviderSnapshot &snap)
{
    if (!doc.isObject())
        return;
    const QJsonObject root = doc.object();
    addClaudeWindow(root, "five_hour", "5-hour limit", "rolling", "five-hour", false, snap);
    addClaudeWindow(root, "seven_day", "Weekly limit", "weekly", "weekly", false, snap);
    addClaudeWindow(root, "seven_day_opus", "Opus weekly limit", "weekly", "opus-weekly", true, snap);
    addClaudeWindow(root, "seven_day_sonnet", "Sonnet weekly limit", "weekly", "sonnet-weekly", true, snap);
    const QJsonObject extra = root.value("extra_usage").toObject();
    if (extra.value("is_enabled").toBool()) {
        const double used = extra.value("used_credits").toDouble();
        const double limit = extra.value("monthly_limit").toDouble();
        const QString currency = extra.value("currency").toString("USD").toUpper();
        if (limit > 0) {
            LimitInfo l = quotaLimit("claude-extra-usage", "Extra usage this month", "budget",
                                     "monthly", currency.toLower(), used, limit, {}, "Claude OAuth usage API", "high");
            snap.limits.append(l);
        }
        snap.details.append(QStringLiteral("Extra usage: %1 / %2 %3").arg(used, 0, 'f', 2).arg(limit, 0, 'f', 2).arg(currency));
    }
    const QString plan = snap.plan.toLower();
    if (!snap.plan.isEmpty()) {
        snap.subscription.source = "auto";
        snap.subscription.name = snap.plan;
        snap.subscription.status = "active";
        snap.subscription.note = "Price and renewal date are not exposed by the Claude usage API";
    } else if (plan.isEmpty()) {
        snap.subscription.source = "auto";
        snap.subscription.name = "Claude subscription";
        snap.subscription.status = "active";
    }
}

void ClaudeCodeProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
    snap.source = "Claude OAuth usage API + local Claude Code logs";
    const QString credPath = expandPath(optionString("credentialsFile", "~/.claude/.credentials.json"));
    QString token;
    QFile f(credPath);
    if (f.open(QIODevice::ReadOnly)) {
        QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
        const QJsonObject oauth = root.value("claudeAiOauth").toObject();
        token = oauth.value("accessToken").toString();
        const QString sub = oauth.value("subscriptionType").toString();
        if (!sub.isEmpty()) {
            if (sub.contains("max", Qt::CaseInsensitive))
                snap.plan = "Claude Max";
            else if (sub.contains("pro", Qt::CaseInsensitive))
                snap.plan = "Claude Pro";
            else
                snap.plan = sub.left(1).toUpper() + sub.mid(1);
        }
        const double expiresAt = oauth.value("expiresAt").toDouble();
        if (!token.isEmpty() && expiresAt > 0 && expiresAt / 1000.0 < QDateTime::currentSecsSinceEpoch()) {
            snap.authStatus = "expired";
            snap.connection = "error";
            snap.error = "Claude Code OAuth session expired; re-authenticate with the Claude CLI (the monitor never refreshes tokens)";
            snap.confidence = "unavailable";
            QString expiredLocalNote;
            readClaudeProjects(expandPath(optionString("projectsDir", "~/.claude/projects")), snap, expiredLocalNote);
            if (!expiredLocalNote.isEmpty())
                markUnavailable(snap, "local stats", expiredLocalNote);
            done(snap);
            return;
        }
    }
    if (token.isEmpty())
        token = resolveSecret();
    QString localNote;
    readClaudeProjects(expandPath(optionString("projectsDir", "~/.claude/projects")), snap, localNote);
    if (!localNote.isEmpty())
        markUnavailable(snap, "local stats", localNote);

    if (token.isEmpty()) {
        snap.authStatus = "missing_key";
        snap.connection = "not_configured";
        snap.error = "Claude Code login not found";
        snap.confidence = "unavailable";
        markUnavailable(snap, "usage", QStringLiteral("Claude account limits require an OAuth login from Claude Code (~/.claude/.credentials.json); API keys cannot read them"));
        done(snap);
        return;
    }
    const QString urlStr = optionString("usageUrl", "https://api.anthropic.com/api/oauth/usage");
    const QList<QPair<QByteArray, QByteArray>> headers = {
        {"Authorization", "Bearer " + token.toUtf8()},
        {"Accept", "application/json"},
        {"Content-Type", "application/json"},
        {"anthropic-beta", "oauth-2025-04-20"},
        {"User-Agent", "claude-code/2.1.0"},
    };
    m_http.get(QUrl(urlStr), headers, 15000, [this, snap, done](const HttpResponse &resp) mutable {
        if (resp.status == 401 || resp.status == 403) {
            snap.authStatus = "expired";
            snap.connection = "error";
            snap.error = "Claude OAuth token was rejected (HTTP 401/403); re-authenticate with Claude Code";
            snap.confidence = "unavailable";
        } else if (!resp.ok()) {
            snap.authStatus = "unknown";
            snap.connection = "error";
            snap.error = resp.error.isEmpty()
                             ? QStringLiteral("Claude usage request failed (HTTP %1)").arg(resp.status)
                             : resp.error;
            snap.confidence = "unavailable";
        } else {
            snap.authStatus = "authorized";
            snap.connection = "online";
            snap.confidence = "live";
            parseUsagePayload(resp.json, snap);
            if (snap.limits.isEmpty()) {
                snap.connection = "degraded";
                snap.error = "Claude usage response contained no limits";
            }
        }
        done(snap);
    });
}

} // namespace aium
