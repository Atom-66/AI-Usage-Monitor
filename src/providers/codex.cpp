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

Capability CodexProvider::declaredCapabilities() const
{
    Capability c;
    c.usage = true;
    c.remaining = true;
    c.reset = true;
    c.subscription = true;
    c.tokens = true;
    c.models = false;
    c.cost = false;
    c.balance = false;
    return c;
}

namespace {
QString titleCase(const QString &s)
{
    if (s.isEmpty())
        return {};
    return s.left(1).toUpper() + s.mid(1);
}

QDateTime resetFromJson(const QJsonValue &v)
{
    return parseResetValue(v);
}

void addWindow(const QJsonObject &w, const QString &fallbackName, const QString &windowKey,
               const QString &idSuffix, ProviderSnapshot &snap)
{
    if (w.isEmpty() || !w.contains("used_percent"))
        return;
    const double used = w.value("used_percent").toDouble();
    const qint64 secs = qint64(w.value("limit_window_seconds").toDouble(0));
    QString name = fallbackName;
    QString window = windowKey;
    if (secs == 18000) {
        name = "5-hour limit";
        window = "rolling";
    } else if (secs == 604800) {
        name = "Weekly limit";
        window = "weekly";
    }
    snap.limits.append(percentLimit("codex-" + idSuffix, name, "subscription", window, used,
                                    resetFromJson(w.value("reset_at")), "Codex usage API", "high"));
}

void readCodexSessions(const QString &dir, ProviderSnapshot &snap, QString &note)
{
    if (!QDir(dir).exists()) {
        note = QStringLiteral("no Codex CLI session logs found at %1").arg(dir);
        return;
    }
    QMap<QDate, DailyPoint> daily;
    qint64 totalIn = 0, totalOut = 0, totalCache = 0, totalReason = 0;
    int files = 0;
    QDirIterator it(dir, {"*.jsonl"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QDateTime modified = QFileInfo(path).lastModified();
        ++files;
        qint64 fileIn = 0, fileOut = 0, fileCache = 0, fileReason = 0;
        QString model = "codex";
        while (!f.atEnd()) {
            const QByteArray line = f.readLine().trimmed();
            if (line.isEmpty())
                continue;
            const QJsonDocument doc = QJsonDocument::fromJson(line);
            if (!doc.isObject())
                continue;
            const QJsonObject o = doc.object();
            const QJsonObject payload = o.value("payload").toObject();
            if (o.value("type").toString() == "session_meta") {
                const QString m = payload.value("model").toString();
                if (!m.isEmpty())
                    model = m;
            } else if (payload.value("type").toString() == "token_count") {
                const QJsonObject info = payload.value("info").toObject();
                QJsonObject total = info.value("total_token_usage").toObject();
                if (total.isEmpty())
                    total = payload.value("total_token_usage").toObject();
                if (!total.isEmpty()) {
                    fileIn = qMax(fileIn, qint64(total.value("input_tokens").toDouble()));
                    fileOut = qMax(fileOut, qint64(total.value("output_tokens").toDouble()));
                    fileCache = qMax(fileCache, qint64(total.value("cached_input_tokens").toDouble()));
                    fileReason = qMax(fileReason, qint64(total.value("reasoning_output_tokens").toDouble()));
                }
            }
        }
        if (fileIn + fileOut > 0) {
            totalIn += fileIn;
            totalOut += fileOut;
            totalCache += fileCache;
            totalReason += fileReason;
            DailyPoint &d = daily[modified.date()];
            d.date = modified.date();
            d.model = model;
            d.inputTokens += fileIn;
            d.outputTokens += fileOut;
            d.requests += 1;
        }
    }
    if (files == 0) {
        note = QStringLiteral("no Codex CLI session logs found at %1").arg(dir);
        return;
    }
    if (totalIn + totalOut <= 0) {
        note = QStringLiteral("Codex session logs contain no token_count events");
        return;
    }
    snap.hasTokens = true;
    snap.inputTokens = totalIn;
    snap.outputTokens = totalOut;
    snap.cacheReadTokens = totalCache;
    snap.reasoningTokens = totalReason;
    ModelUsage m;
    m.model = "codex";
    m.inputTokens = totalIn;
    m.outputTokens = totalOut;
    m.requests = daily.size();
    snap.models.append(m);
    for (const auto &d : daily)
        snap.daily.append(d);
    snap.details.append(QStringLiteral("Local Codex CLI session logs: %1 tokens (medium confidence, derived from rollouts)").arg(totalIn + totalOut));
}
} // namespace

void CodexProvider::parseUsagePayload(const QJsonDocument &doc, ProviderSnapshot &snap)
{
    if (!doc.isObject())
        return;
    const QJsonObject root = doc.object();
    const QJsonObject rate = root.contains("rate_limit") ? root.value("rate_limit").toObject() : root;
    if (!rate.isEmpty()) {
        addWindow(rate.value("primary_window").toObject(), "Session limit", "rolling", "session", snap);
        addWindow(rate.value("secondary_window").toObject(), "Weekly limit", "weekly", "weekly", snap);
        for (const auto &av : rate.value("additional_rate_limits").toArray()) {
            const QJsonObject o = av.toObject();
            const QString name = o.value("name").toString("Additional limit");
            for (const auto &w : o.value("limit_windows").toArray()) {
                const QJsonObject wo = w.toObject();
                LimitInfo l = percentLimit("codex-" + name.toLower().replace(' ', '-') + "-" + wo.value("window_minutes").toString("window"),
                                           name, "subscription", "custom", wo.value("used_percent").toDouble(),
                                           resetFromJson(wo.value("reset_at")), "Codex usage API", "high");
                snap.limits.append(l);
            }
        }
    }
    const QString plan = root.value("plan_type").toString();
    if (!plan.isEmpty()) {
        snap.plan = titleCase(plan);
        snap.subscription.source = "auto";
        snap.subscription.name = QStringLiteral("ChatGPT ") + snap.plan;
        snap.subscription.status = "active";
        snap.subscription.note = "Price and renewal date are managed by OpenAI and not exposed by the usage API";
    }
    const QJsonObject credits = root.value("credits").toObject();
    if (credits.value("has_credits").toBool()) {
        if (credits.value("unlimited").toBool()) {
            snap.details.append("Codex credits: unlimited");
        } else if (credits.contains("balance")) {
            snap.hasBalance = true;
            snap.balanceAmount = credits.value("balance").toDouble();
            snap.balanceCurrency = "USD";
            snap.balanceSource = "live";
        }
    }
    const int banked = root.value("rate_limit_reset_credits").toObject().value("available_count").toInt();
    if (banked > 0)
        snap.details.append(QStringLiteral("Banked rate-limit resets: %1").arg(banked));
    const QString email = root.value("email").toString();
    if (!email.isEmpty())
        snap.account = email;
}

void CodexProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
    snap.source = "Codex/ChatGPT usage API + local Codex CLI logs";
    const QString authPath = expandPath(optionString("authFile", "~/.codex/auth.json"));
    QString token;
    QString accountId;
    QFile f(authPath);
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
        const QJsonObject tokens = root.value("tokens").toObject();
        token = tokens.value("access_token").toString();
        accountId = tokens.value("account_id").toString();
    }
    if (token.isEmpty())
        token = resolveSecret();
    readCodexSessions(expandPath(optionString("sessionsDir", "~/.codex/sessions")), snap, snap.error);
    if (snap.error.startsWith("no Codex CLI session logs"))
        markUnavailable(snap, "local stats", snap.error);
    const QString localNote = snap.error;
    snap.error.clear();

    if (token.isEmpty()) {
        snap.authStatus = "missing_key";
        snap.connection = "not_configured";
        snap.error = "Codex CLI login not found";
        snap.confidence = "unavailable";
        markUnavailable(snap, "usage", QStringLiteral("ChatGPT/Codex usage requires a Codex CLI login (~/.codex/auth.json); no token found"));
        done(snap);
        return;
    }
    const QString urlStr = optionString("usageUrl", "https://chatgpt.com/backend-api/wham/usage");
    QList<QPair<QByteArray, QByteArray>> headers = {
        {"Authorization", "Bearer " + token.toUtf8()},
        {"Accept", "application/json"},
        {"User-Agent", "codex-cli"},
    };
    if (!accountId.isEmpty())
        headers.append({"ChatGPT-Account-ID", accountId.toUtf8()});
    m_http.get(QUrl(urlStr), headers, 15000, [this, snap, done](const HttpResponse &resp) mutable {
        if (resp.status == 401 || resp.status == 403) {
            snap.authStatus = "expired";
            snap.connection = "error";
            snap.error = "Codex session token was rejected (HTTP 401/403); run `codex login` again";
            snap.confidence = "unavailable";
        } else if (!resp.ok()) {
            snap.authStatus = "unknown";
            snap.connection = "error";
            snap.error = resp.error.isEmpty()
                             ? QStringLiteral("Codex usage request failed (HTTP %1)").arg(resp.status)
                             : resp.error;
            snap.confidence = "unavailable";
        } else {
            snap.authStatus = "authorized";
            snap.connection = "online";
            snap.confidence = "live";
            parseUsagePayload(resp.json, snap);
            if (snap.limits.isEmpty()) {
                snap.connection = "degraded";
                snap.error = "Codex usage response contained no rate-limit windows";
            }
        }
        done(snap);
    });
}

} // namespace aium
