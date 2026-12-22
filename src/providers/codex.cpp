#include "providers/providers.h"
#include "providers/helpers.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <functional>
#include <memory>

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

QByteArray decodeJwtPayload(const QString &jwt)
{
    const QStringList parts = jwt.split('.');
    if (parts.size() < 2)
        return {};
    QByteArray b = parts.at(1).toLatin1();
    b = b.replace('-', '+').replace('_', '/');
    while (b.size() % 4 != 0)
        b.append('=');
    return QByteArray::fromBase64(b);
}

// Returns the JWT "exp" claim in Unix milliseconds, or 0 when unavailable.
qint64 jwtExpMs(const QString &token)
{
    const QJsonDocument doc = QJsonDocument::fromJson(decodeJwtPayload(token));
    if (!doc.isObject())
        return 0;
    const QJsonValue v = doc.object().value(QStringLiteral("exp"));
    if (!v.isDouble())
        return 0;
    const qint64 secs = qint64(v.toDouble());
    return secs > 0 ? secs * 1000 : 0;
}

QString jwtAccountId(const QString &idToken)
{
    const QJsonDocument doc = QJsonDocument::fromJson(decodeJwtPayload(idToken));
    if (!doc.isObject())
        return {};
    const QJsonObject auth = doc.object().value(QStringLiteral("https://api.openai.com/auth")).toObject();
    return auth.value(QStringLiteral("chatgpt_account_id")).toString().trimmed();
}

bool writeAuthAtomic(const QString &path, const QJsonObject &root, QString *error)
{
    const QFileInfo fi(path);
    if (!QDir().mkpath(fi.absolutePath())) {
        if (error)
            *error = QStringLiteral("cannot create auth directory");
        return false;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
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

struct CodexCtx {
    ProviderSnapshot snap;
    Provider::Done done;
    QString token;
    QString refreshToken;
    QString idToken;
    QString accountId;
    QString authPath;
    QString usageUrl;
    QString refreshUrl;
    QString clientId;
    QJsonObject authRoot;
    bool fromAuthFile = false;
    bool refreshed = false;
    bool finished = false;
    HttpClient http;
    FormHttp form;
    std::function<void()> runUsage;
    std::function<void(bool)> runRefresh;
};

void finishExpired(const std::shared_ptr<CodexCtx> &ctx, const QString &technical)
{
    if (ctx->finished)
        return;
    ctx->finished = true;
    ProviderSnapshot &snap = ctx->snap;
    snap.authStatus = QStringLiteral("expired");
    snap.connection = QStringLiteral("error");
    snap.error = QStringLiteral("Codex authorization expired. Sign in again.");
    snap.confidence = QStringLiteral("unavailable");
    snap.unavailable.append(QStringLiteral("usage: ") + technical);
    ctx->done(snap);
}

void finishTransient(const std::shared_ptr<CodexCtx> &ctx, const QString &message)
{
    if (ctx->finished)
        return;
    ctx->finished = true;
    ctx->snap.authStatus = QStringLiteral("unknown");
    ctx->snap.connection = QStringLiteral("error");
    ctx->snap.error = message;
    ctx->snap.confidence = QStringLiteral("unavailable");
    ctx->done(ctx->snap);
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
    QString refreshToken;
    QString idToken;
    QString accountId;
    QJsonObject authRoot;
    bool fromAuthFile = false;
    {
        QFile f(authPath);
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
            if (doc.isObject()) {
                authRoot = doc.object();
                const QJsonObject tokens = authRoot.value("tokens").toObject();
                token = tokens.value("access_token").toString().trimmed();
                refreshToken = tokens.value("refresh_token").toString().trimmed();
                idToken = tokens.value("id_token").toString().trimmed();
                accountId = tokens.value("account_id").toString().trimmed();
                if (!token.isEmpty())
                    fromAuthFile = true;
            }
        }
    }
    if (token.isEmpty()) {
        token = resolveSecret().trimmed();
        if (token.startsWith('{')) {
            const QJsonObject o = QJsonDocument::fromJson(token.toUtf8()).object();
            QString access = o.value(QStringLiteral("access_token")).toString().trimmed();
            if (access.isEmpty())
                access = o.value(QStringLiteral("access")).toString().trimmed();
            if (access.isEmpty())
                access = o.value(QStringLiteral("key")).toString().trimmed();
            if (!access.isEmpty())
                token = access;
        }
    }

    readCodexSessions(expandPath(optionString("sessionsDir", "~/.codex/sessions")), snap, snap.error);
    if (snap.error.startsWith("no Codex CLI session logs"))
        markUnavailable(snap, "local stats", snap.error);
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

    auto ctx = std::make_shared<CodexCtx>();
    ctx->snap = snap;
    ctx->done = done;
    ctx->token = token;
    ctx->refreshToken = refreshToken;
    ctx->idToken = idToken;
    ctx->accountId = accountId;
    ctx->authPath = authPath;
    ctx->authRoot = authRoot;
    ctx->fromAuthFile = fromAuthFile;
    ctx->usageUrl = optionString("usageUrl", "https://chatgpt.com/backend-api/wham/usage");
    ctx->refreshUrl = optionString("refreshUrl", "https://auth.openai.com/oauth/token");
    ctx->clientId = optionString("clientId", "app_EMoamEEZ73f0CkXaXp7hrann");

    const std::weak_ptr<CodexCtx> wp = ctx;
    m_fetchState = ctx;

    ctx->runUsage = [wp]() {
        auto ctx = wp.lock();
        if (!ctx || ctx->finished)
            return;
        QList<QPair<QByteArray, QByteArray>> headers = {
            {"Authorization", "Bearer " + ctx->token.toUtf8()},
            {"Accept", "application/json"},
            {"User-Agent", "codex-cli"},
        };
        if (!ctx->accountId.isEmpty())
            headers.append({"ChatGPT-Account-ID", ctx->accountId.toUtf8()});
        ctx->http.get(QUrl(ctx->usageUrl), headers, 15000, [wp](const HttpResponse &resp) {
            auto c = wp.lock();
            if (!c || c->finished)
                return;
            if (resp.status == 401 || resp.status == 403) {
                if (c->fromAuthFile && !c->refreshToken.isEmpty() && !c->refreshed) {
                    c->refreshed = true;
                    c->runRefresh(true);
                    return;
                }
                finishExpired(c, QStringLiteral("usage request rejected (HTTP %1)").arg(resp.status));
                return;
            }
            if (!resp.ok()) {
                finishTransient(c, resp.error.isEmpty()
                                         ? QStringLiteral("Codex usage request failed (HTTP %1)").arg(resp.status)
                                         : resp.error);
                return;
            }
            c->snap.authStatus = "authorized";
            c->snap.connection = "online";
            c->snap.confidence = "live";
            parseUsagePayload(resp.json, c->snap);
            if (c->snap.limits.isEmpty()) {
                c->snap.connection = "degraded";
                c->snap.error = "Codex usage response contained no rate-limit windows";
            }
            c->finished = true;
            c->done(c->snap);
        });
    };

    ctx->runRefresh = [wp](bool after401) {
        auto ctx = wp.lock();
        if (!ctx || ctx->finished)
            return;
        const QList<QPair<QString, QString>> fields = {
            {QStringLiteral("grant_type"), QStringLiteral("refresh_token")},
            {QStringLiteral("client_id"), ctx->clientId},
            {QStringLiteral("refresh_token"), ctx->refreshToken},
        };
        ctx->form.postForm(QUrl(ctx->refreshUrl), fields, 15000,
                           [wp, after401](const HttpResponse &resp) {
                               auto c = wp.lock();
                               if (!c || c->finished)
                                   return;
                               const QJsonObject o = resp.json.object();
                               const QString access = o.value(QStringLiteral("access_token")).toString().trimmed();
                               if (!resp.ok() || access.isEmpty()) {
                                   QString err = o.value(QStringLiteral("error")).toString();
                                   const QString desc = o.value(QStringLiteral("error_description")).toString();
                                   if (err.isEmpty())
                                       err = QStringLiteral("HTTP %1").arg(resp.status);
                                   QString tech = QStringLiteral("token refresh failed (%1").arg(err);
                                   if (!desc.isEmpty())
                                       tech += QStringLiteral(": ") + desc;
                                   tech += ')';
                                   if (after401 || resp.status == 400 || resp.status == 401
                                       || err.contains(QStringLiteral("invalid_grant"), Qt::CaseInsensitive)
                                       || err.contains(QStringLiteral("expired"), Qt::CaseInsensitive)) {
                                       finishExpired(c, tech);
                                       return;
                                   }
                                   // Transient refresh failure before expiry: try the current token.
                                   c->runUsage();
                                   return;
                               }
                               c->token = access;
                               const QString newRefresh = o.value(QStringLiteral("refresh_token")).toString().trimmed();
                               if (!newRefresh.isEmpty())
                                   c->refreshToken = newRefresh;
                               const QString newId = o.value(QStringLiteral("id_token")).toString().trimmed();
                               if (!newId.isEmpty())
                                   c->idToken = newId;
                               QString acct = jwtAccountId(c->idToken);
                               if (acct.isEmpty())
                                   acct = o.value(QStringLiteral("account_id")).toString().trimmed();
                               if (acct.isEmpty())
                                   acct = o.value(QStringLiteral("tokens")).toObject().value(QStringLiteral("account_id")).toString().trimmed();
                               if (!acct.isEmpty())
                                   c->accountId = acct;

                               QJsonObject root = c->authRoot;
                               QJsonObject tokens = root.value("tokens").toObject();
                               tokens.insert(QStringLiteral("access_token"), c->token);
                               if (!c->refreshToken.isEmpty())
                                   tokens.insert(QStringLiteral("refresh_token"), c->refreshToken);
                               if (!c->idToken.isEmpty())
                                   tokens.insert(QStringLiteral("id_token"), c->idToken);
                               if (!c->accountId.isEmpty())
                                   tokens.insert(QStringLiteral("account_id"), c->accountId);
                               root.insert(QStringLiteral("tokens"), tokens);
                               if (root.value(QStringLiteral("auth_mode")).toString().trimmed().isEmpty())
                                   root.insert(QStringLiteral("auth_mode"), QStringLiteral("chatgpt"));
                               root.insert(QStringLiteral("last_refresh"),
                                           QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
                               QString werr;
                               if (!writeAuthAtomic(c->authPath, root, &werr))
                                   c->snap.details.append(
                                       QStringLiteral("Could not update Codex auth file after refresh"));
                               c->authRoot = root;
                               c->runUsage();
                           });
    };

    const qint64 expMs = jwtExpMs(ctx->token);
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (ctx->fromAuthFile && !ctx->refreshToken.isEmpty() && expMs > 0
        && expMs <= nowMs + 300000) {
        ctx->refreshed = true;
        ctx->runRefresh(false);
    } else {
        ctx->runUsage();
    }
}

} // namespace aium
