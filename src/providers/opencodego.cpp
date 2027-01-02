#include "providers/providers.h"
#include "providers/helpers.h"
#include "providers/localstats.h"
#include "core/codexauth.h"
#include "core/detection.h"
#include "core/secretstore.h"
#include "core/settings.h"
#include "core/urlpolicy.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSet>
#include <QSharedPointer>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QAtomicInt>
#include <QSqlError>
#include <QTimer>
#include <functional>
#include <memory>

namespace aium {

namespace {
QString openCodeAuthLockPath()
{
    return SettingsStore::dataDir() + QStringLiteral("/opencode-auth.lock");
}

// Drop the advisory lock and remove its (empty) lock file while the lock is still
// held, so the data directory is left without stale lock files after a refresh.
void releaseOpenCodeLock(const QSharedPointer<CodexAuth::ProcessLock> &lock)
{
    if (!lock)
        return;
    if (lock->isLocked())
        QFile::remove(lock->path());
    lock->unlock();
}

QString openDbReadOnly(const QString &path)
{
    static QAtomicInt counter{0};
    const QString conn = QStringLiteral("aium_ro_%1").arg(counter.fetchAndAddRelaxed(1));
    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", conn);
    db.setDatabaseName(path);
    db.setConnectOptions("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=1500");
    if (!db.open()) {
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(conn);
        return {};
    }
    return conn;
}

void closeDb(const QString &conn)
{
    if (conn.isEmpty())
        return;
    {
        QSqlDatabase db = QSqlDatabase::database(conn, false);
        if (db.isOpen())
            db.close();
    }
    QSqlDatabase::removeDatabase(conn);
}

struct OCCred {
    QString bearer;
    QString refresh;
    QString orgId;
    qint64 expiresAtMs = 0;
    bool oauth = false;
    bool fromStore = false;
    QString source;
};

// Accepts a plain API key or a token-set JSON object. Only the app-managed
// token set ({"type":"oauth",...}) is refreshed and re-saved.
OCCred parseOCCred(const QString &raw)
{
    OCCred c;
    const QString t = raw.trimmed();
    if (t.isEmpty())
        return c;
    if (t.startsWith('{')) {
        QJsonParseError pe;
        const QJsonDocument doc = QJsonDocument::fromJson(t.toUtf8(), &pe);
        if (pe.error == QJsonParseError::NoError && doc.isObject()) {
            const QJsonObject o = doc.object();
            const QString type = o.value(QStringLiteral("type")).toString();
            QString access = o.value(QStringLiteral("access_token")).toString().trimmed();
            if (access.isEmpty())
                access = o.value(QStringLiteral("access")).toString().trimmed();
            if (type == QLatin1String("oauth") || !access.isEmpty()) {
                c.bearer = access;
                c.refresh = o.value(QStringLiteral("refresh_token")).toString().trimmed();
                if (c.refresh.isEmpty())
                    c.refresh = o.value(QStringLiteral("refresh")).toString().trimmed();
                c.oauth = true;
                double exp = 0;
                if (o.contains(QStringLiteral("expires_at")))
                    exp = o.value(QStringLiteral("expires_at")).toDouble();
                else if (o.contains(QStringLiteral("expires")))
                    exp = o.value(QStringLiteral("expires")).toDouble();
                qint64 e = qint64(exp);
                if (e > 0 && e < 100000000000LL)
                    e *= 1000;
                c.expiresAtMs = e;
                c.orgId = o.value(QStringLiteral("org_id")).toString();
                if (c.orgId.isEmpty())
                    c.orgId = o.value(QStringLiteral("orgId")).toString();
                return c;
            }
            const QString key = o.value(QStringLiteral("key")).toString().trimmed();
            if (!key.isEmpty()) {
                c.bearer = key;
                return c;
            }
        }
    }
    c.bearer = t;
    return c;
}

QString oauthTokenSetJson(const OCCred &c)
{
    QJsonObject o{
        {QStringLiteral("type"), QStringLiteral("oauth")},
        {QStringLiteral("access_token"), c.bearer},
        {QStringLiteral("refresh_token"), c.refresh},
    };
    if (c.expiresAtMs > 0)
        o.insert(QStringLiteral("expires_at"), double(c.expiresAtMs));
    if (!c.orgId.isEmpty())
        o.insert(QStringLiteral("org_id"), c.orgId);
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

struct OCFetch {
    ProviderSnapshot snap;
    OpenCodeGoProvider::Done done;
    QString baseUrl;
    QString consoleUrl;
    QVector<OCCred> fallbacks;
    int nextFallback = 0;
    QSet<QString> tried;
    bool refreshTried = false;
    bool finished = false;
    QString lastTechnical;
    int lastStatus = 0;
    QSharedPointer<CodexAuth::ProcessLock> refreshLock;
    std::function<void(const OCCred &, bool)> runUsage;
    std::function<void()> tryFallback;
    std::function<void(const OCCred &, int)> refreshAndRetry;
};
} // namespace

QString OpenCodeGoProvider::existingSecret(QString *source) const
{
    return Detection::existingOpenCodeKey(source);
}

QString OpenCodeGoProvider::resolveSecret() const
{
    for (const char *env : {"OPENCODE_GO_API_KEY", "OPENCODE_API_KEY"}) {
        const QString v = qEnvironmentVariable(env).trimmed();
        if (!v.isEmpty())
            return v;
    }
    const QString fromStore = secretValue(m_config.secretKey).trimmed();
    if (!fromStore.isEmpty())
        return fromStore;
    const QString keyFile = expandPath(optionString(QStringLiteral("keyFile")));
    if (!keyFile.isEmpty()) {
        QFileInfo fi(keyFile);
        if (fi.exists() && fi.size() <= 8192) {
            QFile f(keyFile);
            if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
                const QString v = QString::fromUtf8(f.readAll()).trimmed();
                if (!v.isEmpty())
                    return v;
            }
        }
    }
    return existingSecret();
}

QString OpenCodeGoProvider::secretSourceDescription() const
{
    for (const char *env : {"OPENCODE_GO_API_KEY", "OPENCODE_API_KEY"}) {
        if (!qEnvironmentVariable(env).trimmed().isEmpty())
            return QStringLiteral("env:") + QString::fromLatin1(env);
    }
    if (!secretValue(m_config.secretKey).trimmed().isEmpty())
        return QStringLiteral("secret-store");
    const QString keyFile = expandPath(optionString(QStringLiteral("keyFile")));
    if (!keyFile.isEmpty() && QFileInfo::exists(keyFile) && QFileInfo(keyFile).size() <= 8192)
        return QStringLiteral("key-file");
    const QString src = Detection::existingOpenCodeSource();
    if (!src.isEmpty())
        return QStringLiteral("opencode-cli:") + src;
    return QStringLiteral("missing");
}

Capability OpenCodeGoProvider::declaredCapabilities() const
{
    Capability c;
    c.usage = true;
    c.remaining = true;
    c.reset = true;
    c.tokens = true;
    c.models = true;
    c.subscription = false;
    c.cost = false;
    c.balance = false;
    return c;
}

bool OpenCodeGoProvider::parseUsage(const QJsonDocument &doc, QVector<LimitInfo> &limits, QString &error)
{
    if (!doc.isObject()) {
        error = QStringLiteral("invalid JSON response");
        return false;
    }
    const QJsonObject usage = doc.object().value("usage").toObject();
    if (usage.isEmpty()) {
        error = QStringLiteral("response has no usage object");
        return false;
    }
    struct Win { const char *key; const char *id; const char *label; const char *window; };
    const Win wins[] = {
        {"rolling", "opencode-rolling", "5-hour limit", "rolling"},
        {"weekly", "opencode-weekly", "Weekly limit", "weekly"},
        {"monthly", "opencode-monthly", "Monthly allowance", "monthly"},
    };
    for (const auto &w : wins) {
        if (!usage.contains(w.key))
            continue;
        const QJsonObject o = usage.value(w.key).toObject();
        if (!o.contains("percent") || o.value("percent").isNull())
            continue;
        const double used = o.value("percent").toDouble();
        const QDateTime reset = parseResetValue(o.value("resetsAt"));
        LimitInfo l = percentLimit(w.id, w.label, "subscription", w.window, used, reset,
                                   "live", "high");
        l.hasUsed = true;
        l.hasMax = false;
        l.hasRemaining = true;
        l.max = 0.0;
        l.remaining = 100.0 - l.used;
        if (o.value("status").toString() == "rate-limited")
            l.note = QStringLiteral("rate-limited");
        limits.append(l);
    }
    if (limits.isEmpty()) {
        error = QStringLiteral("no usage windows in response");
        return false;
    }
    return true;
}

void OpenCodeGoProvider::readLocalStats(ProviderSnapshot &snap) const
{
    const QString path = expandPath(optionString("dbPath", "~/.local/share/opencode/opencode.db"));
    if (!QFileInfo::exists(path)) {
        markUnavailable(snap, "local stats",
                        QStringLiteral("OpenCode database not found at %1").arg(path));
        return;
    }
    const QString signature = localstats::databaseSignature(path);
    const QString cacheKey = QStringLiteral("opencode:") + path;
    ProviderSnapshot cached;
    if (localstats::lookupSnapshot(cacheKey, signature, cached)) {
        localstats::mergeSnapshot(snap, cached);
        return;
    }
    const QString conn = openDbReadOnly(path);
    if (conn.isEmpty()) {
        markUnavailable(snap, "local stats", QStringLiteral("cannot open OpenCode database read-only"));
        return;
    }
    ProviderSnapshot local;
    bool queryOk = false;
    {
        QSqlDatabase db = QSqlDatabase::database(conn, false);
        QSqlQuery q(db);
        if (q.exec("SELECT COALESCE(json_extract(model,'$.id'), model), "
                   "SUM(tokens_input), SUM(tokens_output), SUM(tokens_cache_read), "
                   "SUM(tokens_reasoning), SUM(cost), COUNT(*) "
                   "FROM session_v2 WHERE tokens_input IS NOT NULL GROUP BY 1")) {
            queryOk = true;
            while (q.next()) {
                ModelUsage m;
                m.model = q.value(0).toString();
                m.inputTokens = q.value(1).toLongLong();
                m.outputTokens = q.value(2).toLongLong();
                m.requests = q.value(6).toLongLong();
                m.cost = q.value(5).toDouble();
                m.currency = "USD";
                local.inputTokens += m.inputTokens;
                local.outputTokens += m.outputTokens;
                local.cacheReadTokens += q.value(3).toLongLong();
                local.reasoningTokens += q.value(4).toLongLong();
                local.requests += m.requests;
                local.models.append(m);
            }
            local.hasTokens = !local.models.isEmpty();
        } else {
            markUnavailable(local, "local stats", q.lastError().text());
        }

        QSqlQuery dq(db);
        if (dq.exec("SELECT date(time_created/1000,'unixepoch'), "
                    "COALESCE(json_extract(model,'$.id'), model), "
                    "SUM(tokens_input), SUM(tokens_output), SUM(cost), COUNT(*) "
                    "FROM session_v2 WHERE time_created IS NOT NULL GROUP BY 1,2 ORDER BY 1")) {
            while (dq.next()) {
                DailyPoint d;
                d.date = QDate::fromString(dq.value(0).toString(), Qt::ISODate);
                d.model = dq.value(1).toString();
                d.inputTokens = dq.value(2).toLongLong();
                d.outputTokens = dq.value(3).toLongLong();
                d.cost = dq.value(4).toDouble();
                d.requests = dq.value(5).toLongLong();
                d.currency = "USD";
                local.daily.append(d);
            }
        }
    }
    closeDb(conn);
    if (queryOk)
        localstats::storeSnapshot(cacheKey, signature, local);
    localstats::mergeSnapshot(snap, local);
}

void OpenCodeGoProvider::finishWithLocal(ProviderSnapshot snap, Done done)
{
    readLocalStats(snap);
    done(snap);
}

void OpenCodeGoProvider::finishAuthFailure(ProviderSnapshot snap, Done done, const QString &technical,
                                           int lastStatus)
{
    snap.authStatus = lastStatus == 403 ? QStringLiteral("expired") : QStringLiteral("unauthorized");
    snap.connection = "error";
    snap.error = QStringLiteral("OpenCode Go authorization failed. Sign in again.");
    snap.confidence = "unavailable";
    markUnavailable(snap, "usage",
                    technical.isEmpty() ? QStringLiteral("OpenCode Go usage request was rejected")
                                        : technical);
    finishWithLocal(snap, done);
}

void OpenCodeGoProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
    snap.source = QStringLiteral("Go usage API + local OpenCode statistics");

    // Both endpoints receive credentials (Bearer token / OAuth refresh token), so
    // enforce https, or http only on localhost/private LAN, before any request.
    const QString base = optionString("baseUrl", "https://opencode.ai/zen/go/v1").trimmed();
    QString console = optionString(QStringLiteral("consoleUrl"), QStringLiteral("https://opencode.ai/console")).trimmed();
    while (console.endsWith('/'))
        console.chop(1);
    if (console.isEmpty())
        console = QStringLiteral("https://opencode.ai/console");
    if (!serviceUrlAllowed(base) || !serviceUrlAllowed(console)) {
        const QString badUrl = !serviceUrlAllowed(base) ? base : console;
        const QString reason = serviceUrlRejection(badUrl);
        snap.authStatus = QStringLiteral("unknown");
        snap.connection = QStringLiteral("error");
        snap.error = QStringLiteral("OpenCode Go endpoint URL rejected: %1").arg(reason);
        snap.confidence = QStringLiteral("unavailable");
        markUnavailable(snap, "usage", QStringLiteral("OpenCode Go endpoint URL is not allowed: %1").arg(reason));
        finishWithLocal(snap, done);
        return;
    }

    // Resolve the configured credential and remember its origin.
    QString raw;
    QString sourceDesc;
    bool fromStore = false;
    for (const char *env : {"OPENCODE_GO_API_KEY", "OPENCODE_API_KEY"}) {
        const QString v = qEnvironmentVariable(env).trimmed();
        if (!v.isEmpty()) {
            raw = v;
            sourceDesc = QStringLiteral("env:") + QString::fromLatin1(env);
            break;
        }
    }
    if (raw.isEmpty()) {
        const QString store = secretValue(m_config.secretKey).trimmed();
        if (!store.isEmpty()) {
            raw = store;
            sourceDesc = QStringLiteral("secret-store");
            fromStore = true;
        }
    }
    if (raw.isEmpty()) {
        const QString keyFile = expandPath(optionString(QStringLiteral("keyFile")));
        QFileInfo fi(keyFile);
        if (!keyFile.isEmpty() && fi.exists() && fi.size() <= 8192) {
            QFile f(keyFile);
            if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
                const QString v = QString::fromUtf8(f.readAll()).trimmed();
                if (!v.isEmpty()) {
                    raw = v;
                    sourceDesc = QStringLiteral("key-file");
                }
            }
        }
    }
    if (raw.isEmpty()) {
        const QVector<Detection::OpenCodeCredential> candidates = Detection::existingOpenCodeCandidates();
        if (!candidates.isEmpty()) {
            raw = candidates.first().value;
            sourceDesc = QStringLiteral("opencode-cli:") + candidates.first().source;
        }
    }

    if (raw.isEmpty()) {
        snap.authStatus = "missing_key";
        snap.connection = "not_configured";
        snap.error = "OpenCode Go API key not configured";
        snap.confidence = "unavailable";
        markUnavailable(snap, "usage", QStringLiteral("OpenCode Go API key is not configured (set OPENCODE_GO_API_KEY, a key file, or store it in KWallet)"));
        finishWithLocal(snap, done);
        return;
    }

    OCCred primary = parseOCCred(raw);
    primary.fromStore = fromStore;
    primary.source = sourceDesc;
    if (primary.bearer.isEmpty()) {
        finishAuthFailure(snap, done, QStringLiteral("stored OpenCode Go credential is empty or malformed"),
                          401);
        return;
    }

    auto st = std::make_shared<OCFetch>();
    st->snap = snap;
    st->done = done;
    st->baseUrl = base;
    st->consoleUrl = console;

    QSet<QString> seen;
    seen.insert(primary.bearer);
    for (const auto &cand : Detection::existingOpenCodeCandidates()) {
        const OCCred c = parseOCCred(cand.value);
        if (c.bearer.isEmpty() || seen.contains(c.bearer))
            continue;
        seen.insert(c.bearer);
        OCCred fallback = c;
        fallback.source = cand.source;
        fallback.fromStore = false;
        st->fallbacks.append(fallback);
    }

    const std::weak_ptr<OCFetch> wp = st;

    st->tryFallback = [this, wp]() {
        auto st = wp.lock();
        if (!st || st->finished)
            return;
        while (st->nextFallback < st->fallbacks.size()) {
            const OCCred c = st->fallbacks.at(st->nextFallback++);
            if (c.bearer.isEmpty() || st->tried.contains(c.bearer))
                continue;
            st->snap.details.append(
                QStringLiteral("Trying existing OpenCode CLI authorization (%1)").arg(c.source));
            st->runUsage(c, false);
            return;
        }
        st->finished = true;
        const QString technical = st->lastTechnical.isEmpty()
                                      ? QStringLiteral("all OpenCode Go credentials were rejected")
                                      : st->lastTechnical;
        finishAuthFailure(st->snap, st->done, technical, st->lastStatus);
    };

    st->runUsage = [this, wp](const OCCred &cred, bool primaryAttempt) {
        auto st = wp.lock();
        if (!st || st->finished)
            return;
        st->tried.insert(cred.bearer);
        const QString base = st->baseUrl;
        const QString bearer = cred.bearer;
        const QList<QPair<QByteArray, QByteArray>> headers = {
            {QByteArrayLiteral("Authorization"), QByteArrayLiteral("Bearer ") + bearer.toUtf8()},
            {QByteArrayLiteral("Accept"), QByteArrayLiteral("application/json")}};
        m_http.get(QUrl(base + "/usage"), headers, 12000,
                   [this, st, cred, primaryAttempt, base, bearer](const HttpResponse &resp) {
                       if (st->finished)
                           return;
                       if (resp.status == 401 || resp.status == 403) {
                           st->lastStatus = resp.status;
                           st->lastTechnical = QStringLiteral("usage request rejected (HTTP %1)").arg(resp.status);
                           if (primaryAttempt && !st->refreshTried && cred.oauth && !cred.refresh.isEmpty()) {
                               st->refreshTried = true;
                               st->refreshAndRetry(cred, 0);
                               return;
                           }
                           st->tryFallback();
                           return;
                       }
                       if (!resp.ok()) {
                           st->finished = true;
                           st->snap.authStatus = "unknown";
                           st->snap.connection = "error";
                           st->snap.error = resp.error.isEmpty()
                                                ? QStringLiteral("OpenCode Go usage request failed (HTTP %1)").arg(resp.status)
                                                : resp.error;
                           st->snap.confidence = "unavailable";
                           finishWithLocal(st->snap, st->done);
                           return;
                       }
                       QString err;
                       if (!parseUsage(resp.json, st->snap.limits, err)) {
                           st->finished = true;
                           st->snap.connection = "degraded";
                           st->snap.error = QStringLiteral("Could not parse OpenCode Go usage: %1").arg(err);
                           st->snap.confidence = "unavailable";
                           finishWithLocal(st->snap, st->done);
                           return;
                       }
                       st->snap.authStatus = "authorized";
                       st->snap.connection = "online";
                       st->snap.confidence = "live";
                       st->snap.plan = optionString("planName");
                       if (st->snap.plan.isEmpty())
                           st->snap.plan = "OpenCode Go";
                       const QList<QPair<QByteArray, QByteArray>> modelHeaders = {
                           {QByteArrayLiteral("Authorization"), QByteArrayLiteral("Bearer ") + bearer.toUtf8()},
                           {QByteArrayLiteral("Accept"), QByteArrayLiteral("application/json")}};
                       m_http.get(QUrl(base + "/models"), modelHeaders, 12000,
                                  [this, st](const HttpResponse &mresp) {
                                      if (st->finished)
                                          return;
                                      if (mresp.ok() && mresp.json.isObject()) {
                                          QStringList ids;
                                          for (const auto &v : mresp.json.object().value("data").toArray()) {
                                              const QString id = v.toObject().value("id").toString();
                                              if (!id.isEmpty())
                                                  ids.append(id);
                                          }
                                          if (!ids.isEmpty()) {
                                              st->snap.details.append(QStringLiteral("Available models: ") + ids.join(", "));
                                              st->snap.extras.insert("availableModels", ids.size());
                                          }
                                      }
                                      st->finished = true;
                                      finishWithLocal(st->snap, st->done);
                                  });
                   });
    };

    st->refreshAndRetry = [this, wp](const OCCred &cred, int lockAttempts) {
        auto st = wp.lock();
        if (!st || st->finished)
            return;
        if (!serviceUrlAllowed(st->consoleUrl)) {
            st->finished = true;
            st->snap.authStatus = QStringLiteral("unknown");
            st->snap.connection = QStringLiteral("error");
            st->snap.error = QStringLiteral("OpenCode Go endpoint URL rejected: %1")
                                 .arg(serviceUrlRejection(st->consoleUrl));
            st->snap.confidence = QStringLiteral("unavailable");
            releaseOpenCodeLock(st->refreshLock);
            st->refreshLock.clear();
            finishWithLocal(st->snap, st->done);
            return;
        }
        if (!st->refreshLock) {
            // Serialize OAuth token rotation across processes (daemon + app/ctl) with a
            // per-dataDir flock. Retry asynchronously instead of blocking the event loop.
            auto lock = QSharedPointer<CodexAuth::ProcessLock>::create(openCodeAuthLockPath());
            if (!lock->tryLock()) {
                if (lockAttempts < 40) {
                    // Keep the flow state alive until the retry fires.
                    QTimer::singleShot(250, this, [st, cred, lockAttempts]() {
                        if (!st->finished)
                            st->refreshAndRetry(cred, lockAttempts + 1);
                    });
                } else {
                    st->lastTechnical =
                        QStringLiteral("Another OpenCode process is updating the session; try again shortly");
                    st->tryFallback();
                }
                return;
            }
            st->refreshLock = lock;
        }

        // Re-read the stored token set under the lock: a parallel process may already
        // have rotated the refresh token while we waited.
        OCCred current = cred;
        if (cred.fromStore && m_secrets) {
            const OCCred latest = parseOCCred(secretValue(m_config.secretKey).trimmed());
            if (latest.oauth && !latest.bearer.isEmpty()) {
                current = latest;
                current.fromStore = true;
                current.source = cred.source;
            }
        }
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        const bool tokenChanged = !current.bearer.isEmpty() && current.bearer != cred.bearer;
        const bool changedTokenUsable = current.expiresAtMs <= 0 || current.expiresAtMs > nowMs + 300000;
        if (tokenChanged && changedTokenUsable) {
            releaseOpenCodeLock(st->refreshLock);
            st->refreshLock.clear();
            st->runUsage(current, false);
            return;
        }

        const QString console = st->consoleUrl;
        const QString refreshToken = current.refresh.isEmpty() ? cred.refresh : current.refresh;
        const QList<QPair<QString, QString>> fields = {
            {QStringLiteral("grant_type"), QStringLiteral("refresh_token")},
            {QStringLiteral("refresh_token"), refreshToken},
            {QStringLiteral("client_id"), QStringLiteral("opencode-cli")},
        };
        m_form.postForm(QUrl(console + QStringLiteral("/auth/device/token")), fields, 15000,
                        [this, st, current](const HttpResponse &resp) {
                            if (st->finished) {
                                releaseOpenCodeLock(st->refreshLock);
                                st->refreshLock.clear();
                                return;
                            }
                            const QJsonObject o = resp.json.object();
                            const QString access = o.value(QStringLiteral("access_token")).toString().trimmed();
                            if (!resp.ok() || access.isEmpty()) {
                                QString reason = o.value(QStringLiteral("error")).toString();
                                if (reason.isEmpty())
                                    reason = QStringLiteral("HTTP %1").arg(resp.status);
                                st->lastTechnical = QStringLiteral("OAuth token refresh failed (%1)").arg(reason);
                                releaseOpenCodeLock(st->refreshLock);
                                st->refreshLock.clear();
                                st->tryFallback();
                                return;
                            }
                            OCCred fresh = current;
                            fresh.bearer = access;
                            const QString newRefresh = o.value(QStringLiteral("refresh_token")).toString().trimmed();
                            if (!newRefresh.isEmpty())
                                fresh.refresh = newRefresh;
                            const bool expOk = o.value(QStringLiteral("expires_in")).isDouble();
                            const qint64 secs = qint64(o.value(QStringLiteral("expires_in")).toDouble());
                            if (expOk && secs > 0)
                                fresh.expiresAtMs = QDateTime::currentMSecsSinceEpoch() + secs * 1000;
                            else if (o.contains(QStringLiteral("expires_at")))
                                fresh.expiresAtMs = qint64(o.value(QStringLiteral("expires_at")).toDouble());
                            else
                                fresh.expiresAtMs = 0;
                            const QString newOrg = o.value(QStringLiteral("org_id")).toString();
                            if (!newOrg.isEmpty())
                                fresh.orgId = newOrg;
                            if (fresh.fromStore && m_secrets) {
                                QString serr;
                                const bool saved = m_secrets->set(m_config.secretKey, oauthTokenSetJson(fresh), &serr);
                                if (!saved) {
                                    st->snap.details.append(
                                        QStringLiteral("Refreshed OpenCode Go token could not be saved to the secret store: %1")
                                            .arg(serr.isEmpty() ? QStringLiteral("unknown error") : serr));
                                } else {
                                    const OCCred stored = parseOCCred(secretValue(m_config.secretKey).trimmed());
                                    if (stored.bearer != fresh.bearer)
                                        st->snap.details.append(QStringLiteral(
                                            "Refreshed OpenCode Go token could not be verified in the secret store"));
                                }
                            }
                            releaseOpenCodeLock(st->refreshLock);
                            st->refreshLock.clear();
                            st->runUsage(fresh, false);
                        });
    };

    // Proactive refresh when the app-managed OAuth token is at/near expiry.
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (primary.oauth && !primary.refresh.isEmpty() && primary.expiresAtMs > 0
        && primary.expiresAtMs <= nowMs + 300000) {
        st->refreshTried = true;
        st->refreshAndRetry(primary, 0);
    } else {
        st->runUsage(primary, true);
    }
}

} // namespace aium