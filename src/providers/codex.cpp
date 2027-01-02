#include "providers/providers.h"
#include "providers/helpers.h"
#include "core/codexauth.h"
#include "core/secretstore.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QPointer>
#include <QSharedPointer>
#include <QTimer>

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

double jsonNumber(const QJsonValue &v, double fallback = 0.0)
{
    if (v.isDouble())
        return v.toDouble();
    if (v.isString()) {
        bool ok = false;
        const double n = v.toString().trimmed().toDouble(&ok);
        return ok ? n : fallback;
    }
    return fallback;
}

qint64 jsonInt(const QJsonValue &v, qint64 fallback = 0)
{
    if (v.isDouble())
        return qint64(v.toDouble());
    if (v.isString()) {
        bool ok = false;
        const qint64 n = v.toString().trimmed().toLongLong(&ok);
        return ok ? n : fallback;
    }
    return fallback;
}

QDateTime resetFromWindow(const QJsonObject &w, const QDateTime &now)
{
    if (w.contains(QStringLiteral("reset_at")))
        return parseResetValue(w.value(QStringLiteral("reset_at")));
    const double after = jsonNumber(w.value(QStringLiteral("reset_after_seconds")), -1.0);
    if (after >= 0)
        return now.addSecs(qint64(after));
    return {};
}

QString windowKeyForSeconds(qint64 secs)
{
    if (secs == 18000)
        return QStringLiteral("rolling");
    if (secs == 604800)
        return QStringLiteral("weekly");
    if (secs == 86400)
        return QStringLiteral("daily");
    if (secs == 2592000)
        return QStringLiteral("monthly");
    if (secs == 3600)
        return QStringLiteral("hourly");
    return QStringLiteral("custom");
}

QString windowNameForSeconds(qint64 secs, const QString &fallback)
{
    switch (secs) {
    case 18000:
        return QStringLiteral("5-hour limit");
    case 604800:
        return QStringLiteral("Weekly limit");
    case 86400:
        return QStringLiteral("Daily limit");
    case 2592000:
        return QStringLiteral("Monthly limit");
    case 3600:
        return QStringLiteral("Hourly limit");
    default:
        return fallback;
    }
}

void addWindow(const QJsonObject &w, const QString &fallbackName, const QString &windowKey,
               const QString &idSuffix, ProviderSnapshot &snap, const QDateTime &now)
{
    if (w.isEmpty() || !w.contains(QStringLiteral("used_percent"))
        || w.value(QStringLiteral("used_percent")).isNull())
        return;
    const double used = jsonNumber(w.value(QStringLiteral("used_percent")));
    qint64 secs = jsonInt(w.value(QStringLiteral("limit_window_seconds")));
    if (secs <= 0)
        secs = jsonInt(w.value(QStringLiteral("window_minutes"))) * 60;
    QString name = fallbackName;
    QString window = windowKey;
    if (secs > 0) {
        name = windowNameForSeconds(secs, fallbackName);
        const QString mapped = windowKeyForSeconds(secs);
        if (mapped != QLatin1String("custom"))
            window = mapped;
    }
    snap.limits.append(percentLimit(QStringLiteral("codex-") + idSuffix, name, QStringLiteral("subscription"),
                                    window, used, resetFromWindow(w, now),
                                    QStringLiteral("Codex usage API"), QStringLiteral("high")));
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
        QString model = QStringLiteral("codex");
        while (!f.atEnd()) {
            const QByteArray line = f.readLine().trimmed();
            if (line.isEmpty())
                continue;
            const QJsonDocument doc = QJsonDocument::fromJson(line);
            if (!doc.isObject())
                continue;
            const QJsonObject o = doc.object();
            const QJsonObject payload = o.value(QStringLiteral("payload")).toObject();
            if (o.value(QStringLiteral("type")).toString() == QLatin1String("session_meta")) {
                const QString m = payload.value(QStringLiteral("model")).toString();
                if (!m.isEmpty())
                    model = m;
            } else if (payload.value(QStringLiteral("type")).toString() == QLatin1String("token_count")) {
                const QJsonObject info = payload.value(QStringLiteral("info")).toObject();
                QJsonObject total = info.value(QStringLiteral("total_token_usage")).toObject();
                if (total.isEmpty())
                    total = payload.value(QStringLiteral("total_token_usage")).toObject();
                if (!total.isEmpty()) {
                    fileIn = qMax(fileIn, qint64(jsonNumber(total.value(QStringLiteral("input_tokens")))));
                    fileOut = qMax(fileOut, qint64(jsonNumber(total.value(QStringLiteral("output_tokens")))));
                    fileCache = qMax(fileCache, qint64(jsonNumber(total.value(QStringLiteral("cached_input_tokens")))));
                    fileReason = qMax(fileReason, qint64(jsonNumber(total.value(QStringLiteral("reasoning_output_tokens")))));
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
    snap.requests = daily.size();
    ModelUsage m;
    m.model = QStringLiteral("codex");
    m.inputTokens = totalIn;
    m.outputTokens = totalOut;
    m.requests = daily.size();
    snap.models.append(m);
    for (const auto &d : daily)
        snap.daily.append(d);
    snap.details.append(QStringLiteral("Local Codex CLI session logs: %1 tokens (medium confidence, derived from rollouts; not quota usage)")
                            .arg(totalIn + totalOut));
    snap.extras.insert(QStringLiteral("tokensScope"), QStringLiteral("local-logs"));
    snap.extras.insert(QStringLiteral("localInputTokens"), double(totalIn));
    snap.extras.insert(QStringLiteral("localOutputTokens"), double(totalOut));
}

} // namespace

void CodexProvider::parseUsagePayload(const QJsonDocument &doc, ProviderSnapshot &snap)
{
    if (!doc.isObject())
        return;
    const QJsonObject root = doc.object();
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const QJsonObject rate = root.contains(QStringLiteral("rate_limit"))
                                 ? root.value(QStringLiteral("rate_limit")).toObject()
                                 : root;
    if (!rate.isEmpty()) {
        addWindow(rate.value(QStringLiteral("primary_window")).toObject(),
                  QStringLiteral("Session limit"), QStringLiteral("rolling"),
                  QStringLiteral("session"), snap, now);
        addWindow(rate.value(QStringLiteral("secondary_window")).toObject(),
                  QStringLiteral("Weekly limit"), QStringLiteral("weekly"),
                  QStringLiteral("weekly"), snap, now);
        auto addAdditional = [&](const QJsonArray &arr) {
            for (const auto &av : arr) {
                const QJsonObject o = av.toObject();
                const QString name = o.value(QStringLiteral("name")).toString(
                    o.value(QStringLiteral("model")).toString(
                        o.value(QStringLiteral("limit_name")).toString(QStringLiteral("Additional limit"))));
                QString slug = name.toLower();
                slug.replace(' ', '-');
                for (const auto &w : o.value(QStringLiteral("limit_windows")).toArray()) {
                    const QJsonObject windowObj = w.toObject();
                    addWindow(windowObj, name, QStringLiteral("custom"),
                              slug + QStringLiteral("-") + windowObj.value(QStringLiteral("window_minutes")).toString(QStringLiteral("window")),
                              snap, now);
                }
                if (!o.value(QStringLiteral("primary_window")).toObject().isEmpty())
                    addWindow(o.value(QStringLiteral("primary_window")).toObject(), name,
                              QStringLiteral("rolling"), slug + QStringLiteral("-session"), snap, now);
                if (!o.value(QStringLiteral("secondary_window")).toObject().isEmpty())
                    addWindow(o.value(QStringLiteral("secondary_window")).toObject(), name,
                              QStringLiteral("weekly"), slug + QStringLiteral("-weekly"), snap, now);
            }
        };
        const QJsonArray rateAdditional = rate.value(QStringLiteral("additional_rate_limits")).toArray();
        if (!rateAdditional.isEmpty())
            addAdditional(rateAdditional);
        else if (rate != root)
            addAdditional(root.value(QStringLiteral("additional_rate_limits")).toArray());
    }
    const QString plan = root.value(QStringLiteral("plan_type")).toString().trimmed();
    if (!plan.isEmpty()) {
        snap.plan = CodexAuth::planDisplayName(plan);
    }
    if (!snap.plan.isEmpty()) {
        QString subscriptionName = snap.plan;
        if (!subscriptionName.startsWith(QStringLiteral("ChatGPT"), Qt::CaseInsensitive))
            subscriptionName = QStringLiteral("ChatGPT ") + subscriptionName;
        snap.subscription.source = QStringLiteral("auto");
        snap.subscription.name = subscriptionName;
        snap.subscription.status = QStringLiteral("active");
        snap.subscription.note = QStringLiteral("Price and renewal date are managed by OpenAI and not exposed by the usage API");
    }
    const QJsonObject credits = root.value(QStringLiteral("credits")).toObject();
    if (credits.value(QStringLiteral("has_credits")).toBool()) {
        if (credits.value(QStringLiteral("unlimited")).toBool()) {
            snap.details.append(QStringLiteral("Codex credits: unlimited"));
        } else if (credits.contains(QStringLiteral("balance"))) {
            snap.hasBalance = true;
            snap.balanceAmount = jsonNumber(credits.value(QStringLiteral("balance")));
            snap.balanceCurrency = QStringLiteral("USD");
            snap.balanceSource = QStringLiteral("live");
        }
    }
    const int banked = int(jsonInt(root.value(QStringLiteral("rate_limit_reset_credits")).toObject()
                                       .value(QStringLiteral("available_count"))));
    if (banked > 0)
        snap.details.append(QStringLiteral("Banked rate-limit resets: %1").arg(banked));
    const QString email = root.value(QStringLiteral("email")).toString();
    if (!email.isEmpty())
        snap.account = email;
}

void CodexProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
    snap.source = QStringLiteral("ChatGPT / Codex usage API + local Codex CLI logs");
    snap.extras.insert(QStringLiteral("tokensScope"), QStringLiteral("local-logs"));
    QString localNote;
    readCodexSessions(expandPath(optionString(QStringLiteral("sessionsDir"), QStringLiteral("~/.codex/sessions"))),
                      snap, localNote);
    if (!localNote.isEmpty())
        markUnavailable(snap, QStringLiteral("local stats"), localNote);

    struct Flow {
        ProviderSnapshot snap;
        Done done;
        QString source; // app | cli | token
        QString authFile;
        QString lockPath;
        QJsonObject authDoc;
        CodexAuth::TokenInfo info;
        QString usageUrl;
        bool hasRefresh = false;
        bool finished = false;
        QSharedPointer<CodexAuth::ProcessLock> lock;
        std::function<void(const QString &, const QString &, bool)> requestUsage;
        std::function<void(bool, bool, int)> refreshFlow;
    };

    auto flow = QSharedPointer<Flow>::create();
    flow->snap = snap;
    flow->done = done;
    flow->usageUrl = optionString(QStringLiteral("usageUrl"), QString::fromLatin1(CodexAuth::kUsageUrl));

    auto finish = [flow](ProviderSnapshot out) {
        if (flow->finished)
            return;
        flow->finished = true;
        if (flow->lock)
            flow->lock->unlock();
        auto cb = flow->done;
        if (cb)
            cb(out);
    };
    auto failTransient = [flow, finish](const QString &message) {
        ProviderSnapshot out = flow->snap;
        out.connection = QStringLiteral("error");
        out.confidence = QStringLiteral("unavailable");
        out.error = message;
        if (out.authStatus.isEmpty() || out.authStatus == QLatin1String("unknown"))
            out.authStatus = QStringLiteral("unknown");
        finish(out);
    };
    auto failExpired = [flow, finish](const QString &message) {
        ProviderSnapshot out = flow->snap;
        out.authStatus = QStringLiteral("expired");
        out.connection = QStringLiteral("error");
        out.confidence = QStringLiteral("unavailable");
        out.error = message;
        out.extras.insert(QStringLiteral("needsLogin"), true);
        finish(out);
    };

    const QString sourceOpt = optionString(QStringLiteral("codexAuthSource"), QStringLiteral("auto"))
                                  .trimmed().toLower();
    flow->authFile = CodexAuth::resolveAuthFile(optionString(QStringLiteral("authFile"), QStringLiteral("~/.codex/auth.json")));
    flow->lockPath = CodexAuth::lockPathForAuthFile(flow->authFile);

    const QString appSecret = secretValue(m_config.secretKey).trimmed();
    QJsonObject appDoc;
    CodexAuth::TokenInfo appInfo;
    bool appJson = false;
    QString appError;
    if (!appSecret.isEmpty() && appSecret.startsWith('{')) {
        QJsonParseError pe{};
        const QJsonDocument d = QJsonDocument::fromJson(appSecret.toUtf8(), &pe);
        if (d.isObject() && CodexAuth::parseAuthDocument(d.object(), &appInfo)) {
            appDoc = d.object();
            appJson = true;
        } else {
            appError = QStringLiteral("stored ChatGPT session is unreadable; sign in again");
        }
    } else if (!appSecret.isEmpty() && sourceOpt != QLatin1String("cli")
               && sourceOpt != QLatin1String("none")) {
        appInfo = CodexAuth::TokenInfo{};
        appInfo.accessToken = appSecret;
    }

    bool useApp = false, useCli = false;
    if (sourceOpt == QLatin1String("none")) {
        // disconnected: never silently reuse a detected CLI session
    } else if (sourceOpt == QLatin1String("app")) {
        useApp = appJson || !appInfo.accessToken.isEmpty();
    } else if (sourceOpt == QLatin1String("cli")) {
        useCli = true;
    } else {
        // auto: prefer an explicitly stored in-app session, then a detected Codex CLI login
        if (appJson || !appInfo.accessToken.isEmpty())
            useApp = true;
        else if (QFileInfo::exists(flow->authFile))
            useCli = true;
    }

    if (sourceOpt == QLatin1String("none")) {
        flow->snap.authStatus = QStringLiteral("missing_key");
        flow->snap.connection = QStringLiteral("not_configured");
        flow->snap.confidence = QStringLiteral("unavailable");
        flow->snap.error = QStringLiteral("ChatGPT sign-in is disconnected; sign in to ChatGPT to monitor limits");
        markUnavailable(flow->snap, QStringLiteral("usage"), flow->snap.error);
        finish(flow->snap);
        return;
    }

    if (useApp) {
        if (!appJson && appInfo.accessToken.isEmpty()) {
            flow->snap.authStatus = QStringLiteral("missing_key");
            flow->snap.connection = QStringLiteral("not_configured");
            flow->snap.confidence = QStringLiteral("unavailable");
            flow->snap.error = appError.isEmpty()
                                   ? QStringLiteral("ChatGPT sign-in required for subscription limits")
                                   : appError;
            finish(flow->snap);
            return;
        }
        flow->source = appJson ? QStringLiteral("app") : QStringLiteral("token");
        flow->authDoc = appDoc;
        flow->info = appInfo;
        flow->lockPath = CodexAuth::appSessionLockPath();
        flow->snap.extras.insert(QStringLiteral("authSource"), flow->source);
    } else if (useCli) {
        QJsonObject doc;
        QString loadError;
        if (!QFileInfo::exists(flow->authFile)) {
            flow->snap.authStatus = QStringLiteral("missing_key");
            flow->snap.connection = QStringLiteral("not_configured");
            flow->snap.confidence = QStringLiteral("unavailable");
            flow->snap.error = QStringLiteral("Codex CLI session not found at %1; sign in with ChatGPT")
                                   .arg(flow->authFile);
            markUnavailable(flow->snap, QStringLiteral("usage"), flow->snap.error);
            finish(flow->snap);
            return;
        }
        if (!CodexAuth::loadAuthFile(flow->authFile, &doc, &loadError)) {
            flow->snap.authStatus = QStringLiteral("unknown");
            flow->snap.connection = QStringLiteral("error");
            flow->snap.confidence = QStringLiteral("unavailable");
            flow->snap.error = QStringLiteral("Codex CLI session file cannot be read: ") + loadError;
            finish(flow->snap);
            return;
        }
        CodexAuth::TokenInfo info;
        if (!CodexAuth::parseAuthDocument(doc, &info)) {
            // A CLI may be authenticated with an API key only; subscription quota needs ChatGPT OAuth.
            flow->snap.authStatus = QStringLiteral("missing_key");
            flow->snap.connection = QStringLiteral("not_configured");
            flow->snap.confidence = QStringLiteral("unavailable");
            flow->snap.error = QStringLiteral("Codex CLI is not signed in with ChatGPT OAuth; sign in with ChatGPT");
            markUnavailable(flow->snap, QStringLiteral("usage"), flow->snap.error);
            finish(flow->snap);
            return;
        }
        flow->source = QStringLiteral("cli");
        flow->authDoc = doc;
        flow->info = info;
        flow->snap.extras.insert(QStringLiteral("authSource"), QStringLiteral("cli"));
    } else {
        flow->snap.authStatus = QStringLiteral("missing_key");
        flow->snap.connection = QStringLiteral("not_configured");
        flow->snap.confidence = QStringLiteral("unavailable");
        flow->snap.error = QStringLiteral("ChatGPT sign-in required for subscription limits");
        markUnavailable(flow->snap, QStringLiteral("usage"), flow->snap.error);
        finish(flow->snap);
        return;
    }

    auto applyInfoToSnap = [flow]() {
        if (!flow->info.email.isEmpty())
            flow->snap.account = flow->info.email;
        if (!flow->info.planType.isEmpty()) {
            flow->snap.plan = CodexAuth::planDisplayName(flow->info.planType);
            if (flow->snap.subscription.name.isEmpty() && !flow->snap.plan.isEmpty()) {
                QString name = flow->snap.plan;
                if (!name.startsWith(QStringLiteral("ChatGPT"), Qt::CaseInsensitive))
                    name = QStringLiteral("ChatGPT ") + name;
                flow->snap.subscription.source = QStringLiteral("auto");
                flow->snap.subscription.name = name;
                flow->snap.subscription.status = QStringLiteral("active");
                flow->snap.subscription.note =
                    QStringLiteral("Price and renewal date are managed by OpenAI and not exposed by the usage API");
            }
        }
        if (flow->info.expiresAt.isValid())
            flow->snap.extras.insert(QStringLiteral("sessionExpiresAt"),
                                     flow->info.expiresAt.toUTC().toString(Qt::ISODate));
    };
    applyInfoToSnap();
    flow->hasRefresh = !flow->info.refreshToken.isEmpty();

    QPointer<CodexProvider> self(this);

    flow->requestUsage = [self, flow, finish, failExpired](
                       const QString &token, const QString &accountId, bool retried) {
        if (!self || flow->finished)
            return;
        QList<QPair<QByteArray, QByteArray>> headers = {
            {QByteArrayLiteral("Authorization"), QByteArrayLiteral("Bearer ") + token.toUtf8()},
            {QByteArrayLiteral("Accept"), QByteArrayLiteral("application/json")},
            {QByteArrayLiteral("User-Agent"), QByteArrayLiteral("codex_cli_rs")},
        };
        if (!accountId.isEmpty())
            headers.append({QByteArrayLiteral("ChatGPT-Account-ID"), accountId.toUtf8()});
        self->m_http.get(QUrl(flow->usageUrl), headers, 15000,
                         [self, flow, finish, failExpired, retried](
                             const HttpResponse &resp) mutable {
                             if (!self || flow->finished)
                                 return;
                             if (resp.status == 401) {
                                 if (!retried && flow->hasRefresh) {
                                     flow->refreshFlow(true, true, 0);
                                     return;
                                 }
                                 failExpired(QStringLiteral("ChatGPT session was rejected (HTTP 401) — sign in again"));
                                 return;
                             }
                             if (resp.status == 403) {
                                 flow->snap.authStatus = QStringLiteral("authorized");
                                 flow->snap.connection = QStringLiteral("degraded");
                                 flow->snap.confidence = QStringLiteral("unavailable");
                                 flow->snap.error = QStringLiteral("ChatGPT/Codex access was forbidden (HTTP 403); check account entitlement or network/region restrictions");
                                 flow->snap.unavailable.append(QStringLiteral("usage: ") + flow->snap.error);
                                 finish(flow->snap);
                                 return;
                             }
                             if (resp.status == 429) {
                                 flow->snap.authStatus = QStringLiteral("authorized");
                                 flow->snap.connection = QStringLiteral("degraded");
                                 flow->snap.confidence = QStringLiteral("unavailable");
                                 flow->snap.error = QStringLiteral("ChatGPT/Codex usage API is rate-limited (HTTP 429); retry later");
                                 flow->snap.retryAfterSeconds = resp.retryAfterSeconds;
                                 finish(flow->snap);
                                 return;
                             }
                             if (!resp.ok()) {
                                 flow->snap.authStatus = QStringLiteral("unknown");
                                 flow->snap.connection = QStringLiteral("error");
                                 flow->snap.confidence = QStringLiteral("unavailable");
                                 flow->snap.error = !resp.error.isEmpty()
                                                        ? resp.error
                                                        : QStringLiteral("ChatGPT/Codex usage request failed (HTTP %1)").arg(resp.status);
                                 finish(flow->snap);
                                 return;
                             }
                             flow->snap.authStatus = QStringLiteral("authorized");
                             flow->snap.connection = QStringLiteral("online");
                             flow->snap.confidence = QStringLiteral("live");
                             flow->snap.error.clear();
                             flow->snap.lastSuccessAt = QDateTime::currentDateTimeUtc();
                             CodexProvider::parseUsagePayload(resp.json, flow->snap);
                             if (!flow->info.email.isEmpty() && flow->snap.account.isEmpty())
                                 flow->snap.account = flow->info.email;
                             if (!flow->info.planType.isEmpty() && flow->snap.plan.isEmpty())
                                 flow->snap.plan = CodexAuth::planDisplayName(flow->info.planType);
                             if (flow->snap.limits.isEmpty()) {
                                 flow->snap.connection = QStringLiteral("degraded");
                                 flow->snap.confidence = QStringLiteral("unavailable");
                                 flow->snap.error = QStringLiteral("ChatGPT/Codex usage response contained no rate-limit windows");
                             }
                             finish(flow->snap);
                         });
    };

    flow->refreshFlow = [self, flow, finish, failExpired, failTransient, applyInfoToSnap](
                      bool dueToRejected, bool force, int lockAttempts) mutable {
        if (!self || flow->finished)
            return;
        if (flow->info.refreshToken.isEmpty()) {
            if (dueToRejected || flow->info.accessToken.isEmpty()
                || (flow->info.expiresAt.isValid() && flow->info.expiresAt <= QDateTime::currentDateTimeUtc()))
                failExpired(QStringLiteral("ChatGPT session expired — sign in again"));
            else
                flow->requestUsage(flow->info.accessToken, flow->info.accountId, dueToRejected);
            return;
        }
        // Serialize refresh across processes (shared auth.lock for Codex CLI, app lock for KWallet session).
        auto lock = QSharedPointer<CodexAuth::ProcessLock>::create(
            flow->source == QLatin1String("cli") ? flow->lockPath : CodexAuth::appSessionLockPath());
        if (!lock->tryLock()) {
            if (lockAttempts < 40) {
                QTimer::singleShot(250, self, [flow, dueToRejected, force, lockAttempts]() mutable {
                    flow->refreshFlow(dueToRejected, force, lockAttempts + 1);
                });
            } else {
                failTransient(QStringLiteral("Another Codex process is updating the session; try again shortly"));
            }
            return;
        }
        flow->lock = lock;

        // Re-read under the lock: another process may already have rotated the tokens.
        QJsonObject currentDoc = flow->authDoc;
        CodexAuth::TokenInfo currentInfo = flow->info;
        if (flow->source == QLatin1String("cli")) {
            QJsonObject reloaded;
            QString err;
            if (CodexAuth::loadAuthFile(flow->authFile, &reloaded, &err))
                currentDoc = reloaded;
        } else if (flow->source == QLatin1String("app") && self) {
            const QString secret = self->secretValue(self->config().secretKey).trimmed();
            if (!secret.isEmpty() && secret.startsWith('{')) {
                const QJsonDocument d = QJsonDocument::fromJson(secret.toUtf8());
                if (d.isObject() && CodexAuth::parseAuthDocument(d.object(), &currentInfo))
                    currentDoc = d.object();
            }
        }
        CodexAuth::TokenInfo reloadedInfo;
        if (!CodexAuth::parseAuthDocument(currentDoc, &reloadedInfo))
            reloadedInfo = currentInfo;
        const bool tokenChanged = !reloadedInfo.accessToken.isEmpty()
                                  && reloadedInfo.accessToken != flow->info.accessToken;
        const bool changedTokenUsable = !reloadedInfo.accessToken.isEmpty()
                                        && (!reloadedInfo.expiresAt.isValid()
                                            || reloadedInfo.expiresAt > QDateTime::currentDateTimeUtc().addSecs(300));
        if (tokenChanged && changedTokenUsable && dueToRejected) {
            // Someone else refreshed while we waited; use the fresh token.
            flow->authDoc = currentDoc;
            flow->info = reloadedInfo;
            flow->hasRefresh = !flow->info.refreshToken.isEmpty();
            flow->snap.authStatus = QStringLiteral("authorized");
            applyInfoToSnap();
            if (flow->lock) {
                flow->lock->unlock();
                flow->lock.clear();
            }
            flow->requestUsage(flow->info.accessToken, flow->info.accountId, true);
            return;
        }
        flow->authDoc = currentDoc;
        flow->info = reloadedInfo;
        flow->hasRefresh = !flow->info.refreshToken.isEmpty();
        const bool accessUsable = !flow->info.accessToken.isEmpty()
                                  && (!flow->info.expiresAt.isValid()
                                      || flow->info.expiresAt > QDateTime::currentDateTimeUtc());
        if (!force && !dueToRejected && accessUsable && !CodexAuth::shouldRefresh(flow->info)) {
            if (flow->lock) {
                flow->lock->unlock();
                flow->lock.clear();
            }
            flow->requestUsage(flow->info.accessToken, flow->info.accountId, false);
            return;
        }
        if (flow->info.refreshToken.isEmpty()) {
            if (flow->lock) {
                flow->lock->unlock();
                flow->lock.clear();
            }
            if (dueToRejected || !accessUsable)
                failExpired(QStringLiteral("ChatGPT session expired — sign in again"));
            else
                flow->requestUsage(flow->info.accessToken, flow->info.accountId, dueToRejected);
            return;
        }

        // Current Codex CLI refresh request: JSON body, client id from OAuth provenance or default.
        QString clientId = self->optionString(QStringLiteral("clientId")).trimmed();
        if (clientId.isEmpty())
            clientId = flow->info.clientId.isEmpty() ? QString::fromLatin1(CodexAuth::kClientId) : flow->info.clientId;
        QString tokenUrl = self->optionString(QStringLiteral("tokenUrl")).trimmed();
        if (tokenUrl.isEmpty())
            tokenUrl = self->optionString(QStringLiteral("refreshUrl")).trimmed();
        if (tokenUrl.isEmpty()) {
            const QString issuer = flow->info.issuer.trimmed();
            tokenUrl = issuer.isEmpty() ? QString::fromLatin1(CodexAuth::kTokenUrl)
                                        : issuer + QStringLiteral("/oauth/token");
        }
        const QJsonObject body{
            {QStringLiteral("client_id"), clientId},
            {QStringLiteral("grant_type"), QStringLiteral("refresh_token")},
            {QStringLiteral("refresh_token"), flow->info.refreshToken},
        };
        self->m_http.postJson(QUrl(tokenUrl),
                              {{"Accept", "application/json"}, {"Content-Type", "application/json"}},
                              QJsonDocument(body), 20000,
                              [self, flow, finish, failExpired, failTransient](
                                  const HttpResponse &resp) mutable {
                                  if (!self || flow->finished)
                                      return;
                                  const bool usableNow = !flow->info.accessToken.isEmpty()
                                                         && (!flow->info.expiresAt.isValid()
                                                             || flow->info.expiresAt > QDateTime::currentDateTimeUtc());
                                  if (resp.ok() && resp.json.isObject()) {
                                      QJsonObject updated = flow->authDoc;
                                      CodexAuth::TokenInfo newInfo;
                                      QString applyErr;
                                      if (!CodexAuth::applyTokenResponse(updated, resp.json.object(),
                                                                        QDateTime::currentDateTimeUtc(),
                                                                        &newInfo, &applyErr)) {
                                          if (flow->lock)
                                              flow->lock->unlock();
                                          failTransient(QStringLiteral("Could not parse refreshed ChatGPT session: ") + applyErr);
                                          return;
                                      }
                                      bool saved = true;
                                      QString saveErr;
                                      if (flow->source == QLatin1String("cli")) {
                                          saved = CodexAuth::writeAuthFileAtomic(flow->authFile, updated, &saveErr);
                                      } else if (flow->source == QLatin1String("app")) {
                                          if (!self->m_secrets) {
                                              saved = false;
                                              saveErr = QStringLiteral("secure storage unavailable");
                                          } else {
                                              const QString compact = QString::fromUtf8(
                                                  QJsonDocument(updated).toJson(QJsonDocument::Compact));
                                              saved = self->m_secrets->set(self->config().secretKey, compact, &saveErr);
                                          }
                                      }
                                      if (!saved) {
                                          if (flow->lock)
                                              flow->lock->unlock();
                                          failTransient(QStringLiteral("Could not save refreshed ChatGPT session: ") + saveErr);
                                          return;
                                      }
                                      flow->authDoc = updated;
                                      flow->info = newInfo;
                                      flow->hasRefresh = !newInfo.refreshToken.isEmpty();
                                      if (flow->lock) {
                                          flow->lock->unlock();
                                          flow->lock.clear();
                                      }
                                      flow->snap.authStatus = QStringLiteral("authorized");
                                      flow->snap.error.clear();
                                      if (!newInfo.email.isEmpty())
                                          flow->snap.account = newInfo.email;
                                      if (!newInfo.planType.isEmpty())
                                          flow->snap.plan = CodexAuth::planDisplayName(newInfo.planType);
                                      if (newInfo.expiresAt.isValid())
                                          flow->snap.extras.insert(QStringLiteral("sessionExpiresAt"),
                                                                   newInfo.expiresAt.toUTC().toString(Qt::ISODate));
                                      flow->requestUsage(newInfo.accessToken, newInfo.accountId, true);
                                      return;
                                  }
                                  const QJsonObject errBody = resp.json.isObject() ? resp.json.object() : QJsonObject{};
                                  const CodexAuth::RefreshError err =
                                      CodexAuth::classifyRefreshFailure(resp.status, errBody,
                                                                        resp.error.isEmpty() && resp.status == 0
                                                                        ? QStringLiteral("network error") : resp.error);
                                  if (flow->lock) {
                                      flow->lock->unlock();
                                      flow->lock.clear();
                                  }
                                  if (err.kind == CodexAuth::RefreshClassification::PermanentAuthFailure) {
                                      failExpired(err.message);
                                      return;
                                  }
                                  // Transient failures must not be reported as "Authorization expired".
                                  ProviderSnapshot out = flow->snap;
                                  out.authStatus = usableNow ? QStringLiteral("authorized") : QStringLiteral("unknown");
                                  out.connection = QStringLiteral("error");
                                  out.confidence = QStringLiteral("unavailable");
                                  out.error = err.message;
                                  finish(out);
                              });
    };

    const QDateTime now = QDateTime::currentDateTimeUtc();
    const bool accessExpired = flow->info.accessToken.isEmpty()
                               || (flow->info.expiresAt.isValid() && flow->info.expiresAt <= now);
    if (flow->info.refreshToken.isEmpty()) {
        if (accessExpired) {
            failExpired(QStringLiteral("ChatGPT session expired — sign in again"));
            return;
        }
        if (!flow->info.accessToken.isEmpty())
            flow->requestUsage(flow->info.accessToken, flow->info.accountId, false);
        else
            failExpired(QStringLiteral("ChatGPT sign-in required for subscription limits"));
        return;
    }
    if (CodexAuth::shouldRefresh(flow->info, now, 5)) {
        flow->refreshFlow(false, false, 0);
        return;
    }
    flow->requestUsage(flow->info.accessToken, flow->info.accountId, false);
}

} // namespace aium
