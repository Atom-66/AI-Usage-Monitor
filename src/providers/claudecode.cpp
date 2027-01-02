#include "providers/providers.h"
#include "providers/helpers.h"
#include "core/codexauth.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSharedPointer>
#include <QTimer>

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
    snap.source = QStringLiteral("Claude OAuth usage API + local Claude Code logs");
    snap.extras.insert(QStringLiteral("tokensScope"), QStringLiteral("local-logs"));
    snap.extras.insert(QStringLiteral("authSource"), QStringLiteral("cli"));
    const QString credPath = expandPath(optionString("credentialsFile", "~/.claude/.credentials.json"));
    const QString projectsDir = expandPath(optionString("projectsDir", "~/.claude/projects"));

    struct Flow {
        ProviderSnapshot snap;
        Done done;
        QString credPath;
        QString lockPath;
        QJsonObject credDoc;
        QString accessToken;
        QString refreshToken;
        qint64 expiresAtMs = 0;
        QString planType;
        QString tokenUrl;
        bool fromOAuthFile = false;
        bool finished = false;
        QSharedPointer<CodexAuth::ProcessLock> lock;
        std::function<void(bool)> requestUsage;
        std::function<void(bool, int)> refreshThenUse;
    };
    auto flow = QSharedPointer<Flow>::create();
    flow->snap = snap;
    flow->done = done;
    flow->credPath = credPath;
    flow->lockPath = QFileInfo(credPath).absolutePath() + QStringLiteral("/.credentials.json.lock");
    flow->tokenUrl = optionString(QStringLiteral("tokenUrl"),
                                  QStringLiteral("https://platform.claude.com/v1/oauth/token"));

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
    auto failExpired = [flow, finish](const QString &message) {
        ProviderSnapshot out = flow->snap;
        out.authStatus = QStringLiteral("expired");
        out.connection = QStringLiteral("error");
        out.confidence = QStringLiteral("unavailable");
        out.error = message;
        out.extras.insert(QStringLiteral("needsLogin"), true);
        finish(out);
    };

    auto readCredsFromDisk = [flow]() -> bool {
        QFile f(flow->credPath);
        if (!f.open(QIODevice::ReadOnly))
            return false;
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (!doc.isObject())
            return false;
        const QJsonObject root = doc.object();
        const QJsonObject oauth = root.value(QStringLiteral("claudeAiOauth")).toObject();
        if (oauth.isEmpty())
            return false;
        flow->credDoc = root;
        flow->accessToken = oauth.value(QStringLiteral("accessToken")).toString().trimmed();
        flow->refreshToken = oauth.value(QStringLiteral("refreshToken")).toString().trimmed();
        // Claude Code stores expiresAt in milliseconds.
        double expires = oauth.value(QStringLiteral("expiresAt")).toDouble(0);
        if (expires > 0 && expires < 100000000000.0)
            expires *= 1000.0;
        flow->expiresAtMs = qint64(expires);
        const QString sub = oauth.value(QStringLiteral("subscriptionType")).toString();
        flow->planType.clear();
        if (!sub.isEmpty()) {
            if (sub.contains("max", Qt::CaseInsensitive))
                flow->planType = QStringLiteral("Claude Max");
            else if (sub.contains("pro", Qt::CaseInsensitive))
                flow->planType = QStringLiteral("Claude Pro");
            else
                flow->planType = sub.left(1).toUpper() + sub.mid(1);
        }
        return true;
    };

    QString localNote;
    readClaudeProjects(projectsDir, flow->snap, localNote);
    if (!localNote.isEmpty())
        markUnavailable(flow->snap, QStringLiteral("local stats"), localNote);
    if (!flow->planType.isEmpty())
        flow->snap.plan = flow->planType;

    if (!QFileInfo::exists(flow->credPath)) {
        const QString legacy = expandPath(optionString(QStringLiteral("legacyFile"), QStringLiteral("~/.claude.json")));
        if (QFileInfo::exists(legacy)) {
            QFile lf(legacy);
            if (lf.open(QIODevice::ReadOnly)) {
                const QJsonObject lo = QJsonDocument::fromJson(lf.readAll()).object();
                const QJsonObject oauth = lo.value(QStringLiteral("claudeAiOauth")).toObject();
                if (!oauth.isEmpty()) {
                    flow->credDoc = lo;
                    flow->accessToken = oauth.value(QStringLiteral("accessToken")).toString().trimmed();
                    flow->refreshToken = oauth.value(QStringLiteral("refreshToken")).toString().trimmed();
                    double expires = oauth.value(QStringLiteral("expiresAt")).toDouble(0);
                    if (expires > 0 && expires < 100000000000.0)
                        expires *= 1000.0;
                    flow->expiresAtMs = qint64(expires);
                }
            }
        }
    } else {
        flow->fromOAuthFile = readCredsFromDisk();
    }

    if (flow->accessToken.isEmpty()) {
        const QString secret = resolveSecret().trimmed();
        if (secret.startsWith('{')) {
            flow->fromOAuthFile = true;
            const QJsonDocument d = QJsonDocument::fromJson(secret.toUtf8());
            const QJsonObject oauth = d.isObject()
                                          ? d.object().value(QStringLiteral("claudeAiOauth")).toObject()
                                          : QJsonObject{};
            flow->accessToken = oauth.value(QStringLiteral("accessToken")).toString();
            flow->refreshToken = oauth.value(QStringLiteral("refreshToken")).toString();
        } else {
            flow->accessToken = secret;
        }
    }

    if (flow->accessToken.isEmpty()) {
        flow->snap.authStatus = QStringLiteral("missing_key");
        flow->snap.connection = QStringLiteral("not_configured");
        flow->snap.error = QStringLiteral("Claude Code login not found");
        flow->snap.confidence = QStringLiteral("unavailable");
        markUnavailable(flow->snap, QStringLiteral("usage"),
                        QStringLiteral("Claude account limits require an OAuth login from Claude Code (~/.claude/.credentials.json); API keys cannot read them"));
        finish(flow->snap);
        return;
    }

    QPointer<ClaudeCodeProvider> self(this);

    flow->requestUsage = [self, flow, finish, failExpired](bool retried) mutable {
        if (!self || flow->finished)
            return;
        const QList<QPair<QByteArray, QByteArray>> headers = {
            {"Authorization", "Bearer " + flow->accessToken.toUtf8()},
            {"Accept", "application/json"},
            {"Content-Type", "application/json"},
            {"anthropic-beta", "oauth-2025-04-20"},
            {"User-Agent", "claude-code/2.1.0"},
        };
        const QString urlStr = self->optionString("usageUrl", "https://api.anthropic.com/api/oauth/usage");
        self->m_http.get(QUrl(urlStr), headers, 15000,
                         [self, flow, finish, failExpired, retried](
                             const HttpResponse &resp) mutable {
                             if (!self || flow->finished)
                                 return;
                             if (resp.status == 401) {
                                 if (!retried && !flow->refreshToken.isEmpty()) {
                                     flow->refreshThenUse(true, 0);
                                     return;
                                 }
                                 if (!flow->fromOAuthFile) {
                                     ProviderSnapshot out = flow->snap;
                                     out.authStatus = QStringLiteral("unauthorized");
                                     out.connection = QStringLiteral("error");
                                     out.confidence = QStringLiteral("unavailable");
                                     out.error = QStringLiteral("Claude Code OAuth login required (API keys cannot read subscription limits) — sign in with Claude Code");
                                     out.extras.insert(QStringLiteral("needsLogin"), true);
                                     finish(out);
                                 } else {
                                     failExpired(QStringLiteral("Claude Code session expired — sign in again"));
                                 }
                                 return;
                             }
                             if (resp.status == 403) {
                                 flow->snap.authStatus = QStringLiteral("authorized");
                                 flow->snap.connection = QStringLiteral("degraded");
                                 flow->snap.confidence = QStringLiteral("unavailable");
                                 flow->snap.error = QStringLiteral("Claude usage access was forbidden (HTTP 403); check subscription entitlement");
                                 flow->snap.unavailable.append(QStringLiteral("usage: ") + flow->snap.error);
                                 finish(flow->snap);
                                 return;
                             }
                             if (resp.status == 429) {
                                 flow->snap.authStatus = QStringLiteral("authorized");
                                 flow->snap.connection = QStringLiteral("degraded");
                                 flow->snap.confidence = QStringLiteral("unavailable");
                                 flow->snap.error = QStringLiteral("Claude usage API is rate-limited (HTTP 429); retry later");
                                 flow->snap.retryAfterSeconds = resp.retryAfterSeconds;
                                 finish(flow->snap);
                                 return;
                             }
                             if (!resp.ok()) {
                                 flow->snap.authStatus = QStringLiteral("unknown");
                                 flow->snap.connection = QStringLiteral("error");
                                 flow->snap.confidence = QStringLiteral("unavailable");
                                 flow->snap.error = resp.error.isEmpty()
                                                        ? QStringLiteral("Claude usage request failed (HTTP %1)").arg(resp.status)
                                                        : resp.error;
                                 finish(flow->snap);
                                 return;
                             }
                             flow->snap.authStatus = QStringLiteral("authorized");
                             flow->snap.connection = QStringLiteral("online");
                             flow->snap.confidence = QStringLiteral("live");
                             flow->snap.error.clear();
                             flow->snap.lastSuccessAt = QDateTime::currentDateTimeUtc();
                             if (!flow->planType.isEmpty())
                                 flow->snap.plan = flow->planType;
                             ClaudeCodeProvider::parseUsagePayload(resp.json, flow->snap);
                             if (flow->snap.limits.isEmpty()) {
                                 flow->snap.connection = QStringLiteral("degraded");
                                 flow->snap.confidence = QStringLiteral("unavailable");
                                 flow->snap.error = QStringLiteral("Claude usage response contained no limits");
                             }
                             finish(flow->snap);
                         });
    };

    flow->refreshThenUse = [self, flow, finish, failExpired, readCredsFromDisk](bool dueToRejected, int lockAttempts) mutable {
        if (!self || flow->finished)
            return;
        if (flow->refreshToken.isEmpty()) {
            if (dueToRejected || (flow->expiresAtMs > 0 && flow->expiresAtMs <= QDateTime::currentMSecsSinceEpoch()))
                failExpired(QStringLiteral("Claude Code session expired — sign in again"));
            else
                flow->requestUsage(dueToRejected);
            return;
        }
        auto lock = QSharedPointer<CodexAuth::ProcessLock>::create(flow->lockPath);
        if (!lock->tryLock()) {
            if (lockAttempts < 40) {
                QTimer::singleShot(250, self, [flow, dueToRejected, lockAttempts]() mutable {
                    flow->refreshThenUse(dueToRejected, lockAttempts + 1);
                });
            } else {
                ProviderSnapshot out = flow->snap;
                out.connection = QStringLiteral("error");
                out.authStatus = QStringLiteral("unknown");
                out.confidence = QStringLiteral("unavailable");
                out.error = QStringLiteral("Another Claude Code process is updating the session; try again shortly");
                finish(out);
            }
            return;
        }
        flow->lock = lock;

        // Re-read under the lock; if the CLI refreshed meanwhile, use the new token.
        const QString oldAccess = flow->accessToken;
        if (QFileInfo::exists(flow->credPath) && QFileInfo(flow->credPath).size() > 2)
            readCredsFromDisk();
        const bool tokenChanged = !flow->accessToken.isEmpty() && flow->accessToken != oldAccess;
        const bool fresh = flow->expiresAtMs > QDateTime::currentMSecsSinceEpoch() + 60000;
        if (tokenChanged && fresh && dueToRejected) {
            if (flow->lock) {
                flow->lock->unlock();
                flow->lock.clear();
            }
            flow->requestUsage(true);
            return;
        }
        if (!dueToRejected && fresh && !tokenChanged) {
            // Already refreshed by another process while we waited.
            if (flow->lock) {
                flow->lock->unlock();
                flow->lock.clear();
            }
            flow->requestUsage(false);
            return;
        }
        if (flow->refreshToken.isEmpty()) {
            if (flow->lock) {
                flow->lock->unlock();
                flow->lock.clear();
            }
            if (dueToRejected || !fresh)
                failExpired(QStringLiteral("Claude Code session expired — sign in again"));
            else
                flow->requestUsage(dueToRejected);
            return;
        }
        QString clientId = self->optionString(QStringLiteral("clientId"));
        if (clientId.isEmpty())
            clientId = QStringLiteral("9d1c250a-e61b-44d9-88ed-5944d1962f5e");
        const QJsonObject body{
            {QStringLiteral("grant_type"), QStringLiteral("refresh_token")},
            {QStringLiteral("refresh_token"), flow->refreshToken},
            {QStringLiteral("client_id"), clientId},
        };
        self->m_http.postJson(QUrl(flow->tokenUrl),
                              {{"Accept", "application/json"}, {"Content-Type", "application/json"}},
                              QJsonDocument(body), 20000,
                              [self, flow, finish, failExpired](const HttpResponse &resp) mutable {
                                  if (!self || flow->finished)
                                      return;
                                  const bool usableNow = flow->expiresAtMs > QDateTime::currentMSecsSinceEpoch();
                                  if (resp.ok() && resp.json.isObject()) {
                                      const QJsonObject o = resp.json.object();
                                      const QString access = o.value(QStringLiteral("access_token")).toString(
                                          o.value(QStringLiteral("accessToken")).toString()).trimmed();
                                      if (access.isEmpty()) {
                                          if (flow->lock)
                                              flow->lock->unlock();
                                          ProviderSnapshot out = flow->snap;
                                          out.connection = QStringLiteral("error");
                                          out.authStatus = QStringLiteral("unknown");
                                          out.confidence = QStringLiteral("unavailable");
                                          out.error = QStringLiteral("Claude token refresh response contained no access token");
                                          finish(out);
                                          return;
                                      }
                                      const QString refresh = o.value(QStringLiteral("refresh_token")).toString(
                                          o.value(QStringLiteral("refreshToken")).toString()).trimmed();
                                      double expiresIn = o.value(QStringLiteral("expires_in")).toDouble(0);
                                      if (expiresIn <= 0)
                                          expiresIn = o.value(QStringLiteral("expiresIn")).toDouble(0);
                                      qint64 newExpiresMs = 0;
                                      if (expiresIn > 0)
                                          newExpiresMs = QDateTime::currentMSecsSinceEpoch() + qint64(expiresIn * 1000.0);
                                      else if (o.value(QStringLiteral("expires_at")).isDouble())
                                          newExpiresMs = qint64(o.value(QStringLiteral("expires_at")).toDouble());
                                      if (newExpiresMs <= 0)
                                          newExpiresMs = QDateTime::currentMSecsSinceEpoch() + 8 * 3600 * 1000LL;

                                      QJsonObject updatedOauth = flow->credDoc.value(QStringLiteral("claudeAiOauth")).toObject();
                                      updatedOauth.insert(QStringLiteral("accessToken"), access);
                                      if (!refresh.isEmpty())
                                          updatedOauth.insert(QStringLiteral("refreshToken"), refresh);
                                      updatedOauth.insert(QStringLiteral("expiresAt"), double(newExpiresMs));
                                      QJsonObject updatedDoc = flow->credDoc;
                                      updatedDoc.insert(QStringLiteral("claudeAiOauth"), updatedOauth);
                                      bool saved = true;
                                      QString saveErr;
                                      if (QFileInfo::exists(flow->credPath) || !flow->credPath.contains(QStringLiteral(".claude.json"))) {
                                          saved = CodexAuth::writeJsonFileAtomic(flow->credPath, updatedDoc, &saveErr);
                                      } else {
                                          saved = false;
                                          saveErr = QStringLiteral("credentials file not writable");
                                      }
                                      if (!saved) {
                                          if (flow->lock)
                                              flow->lock->unlock();
                                          ProviderSnapshot out = flow->snap;
                                          out.connection = QStringLiteral("error");
                                          out.authStatus = QStringLiteral("unknown");
                                          out.confidence = QStringLiteral("unavailable");
                                          out.error = QStringLiteral("Could not save refreshed Claude Code session: ") + saveErr;
                                          finish(out);
                                          return;
                                      }
                                      flow->credDoc = updatedDoc;
                                      flow->accessToken = access;
                                      if (!refresh.isEmpty())
                                          flow->refreshToken = refresh;
                                      flow->expiresAtMs = newExpiresMs;
                                      if (flow->lock) {
                                          flow->lock->unlock();
                                          flow->lock.clear();
                                      }
                                      flow->snap.authStatus = QStringLiteral("authorized");
                                      flow->snap.error.clear();
                                      flow->requestUsage(true);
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
                                      failExpired(QStringLiteral("Claude Code session expired — sign in again"));
                                      return;
                                  }
                                  ProviderSnapshot out = flow->snap;
                                  out.authStatus = usableNow ? QStringLiteral("authorized") : QStringLiteral("unknown");
                                  out.connection = QStringLiteral("error");
                                  out.confidence = QStringLiteral("unavailable");
                                  if (resp.status == 429)
                                      out.error = QStringLiteral("Claude sign-in service is rate-limited (HTTP 429); retry later");
                                  else if (resp.status >= 500)
                                      out.error = QStringLiteral("Claude sign-in service is temporarily unavailable (HTTP %1)").arg(resp.status);
                                  else if (resp.status == 0)
                                      out.error = QStringLiteral("Could not reach Claude sign-in service: ") + resp.error;
                                  else
                                      out.error = QStringLiteral("Could not refresh Claude Code session (HTTP %1)").arg(resp.status);
                                  finish(out);
                              });
    };

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const bool accessExpired = flow->expiresAtMs > 0 && flow->expiresAtMs <= nowMs;
    const bool nearExpiry = flow->expiresAtMs > 0 && flow->expiresAtMs <= nowMs + 5 * 60 * 1000LL;
    if (accessExpired && flow->refreshToken.isEmpty()) {
        failExpired(QStringLiteral("Claude Code session expired — sign in again"));
        return;
    }
    if (nearExpiry && !flow->refreshToken.isEmpty()) {
        flow->refreshThenUse(false, 0);
        return;
    }
    flow->requestUsage(false);
}

} // namespace aium
