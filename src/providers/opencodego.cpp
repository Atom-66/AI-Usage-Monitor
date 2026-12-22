#include "providers/providers.h"
#include "providers/helpers.h"
#include "core/detection.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QAtomicInt>
#include <QSqlError>

namespace aium {

namespace {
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
    const QString conn = openDbReadOnly(path);
    if (conn.isEmpty()) {
        markUnavailable(snap, "local stats", QStringLiteral("cannot open OpenCode database read-only"));
        return;
    }
    {
        QSqlDatabase db = QSqlDatabase::database(conn, false);
        QSqlQuery q(db);
        if (q.exec("SELECT COALESCE(json_extract(model,'$.id'), model), "
                   "SUM(tokens_input), SUM(tokens_output), SUM(tokens_cache_read), "
                   "SUM(tokens_reasoning), SUM(cost), COUNT(*) "
                   "FROM session_v2 WHERE tokens_input IS NOT NULL GROUP BY 1")) {
            while (q.next()) {
                ModelUsage m;
                m.model = q.value(0).toString();
                m.inputTokens = q.value(1).toLongLong();
                m.outputTokens = q.value(2).toLongLong();
                m.requests = q.value(6).toLongLong();
                m.cost = q.value(5).toDouble();
                m.currency = "USD";
                snap.inputTokens += m.inputTokens;
                snap.outputTokens += m.outputTokens;
                snap.cacheReadTokens += q.value(3).toLongLong();
                snap.reasoningTokens += q.value(4).toLongLong();
                snap.requests += m.requests;
                snap.models.append(m);
            }
            snap.hasTokens = !snap.models.isEmpty();
        } else {
            markUnavailable(snap, "local stats", q.lastError().text());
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
                snap.daily.append(d);
            }
        }
    }
    closeDb(conn);
}

void OpenCodeGoProvider::finishWithLocal(ProviderSnapshot snap, Done done)
{
    readLocalStats(snap);
    done(snap);
}

void OpenCodeGoProvider::fetchUsage(const QString &token, bool triedFallback, ProviderSnapshot snap, Done done)
{
    snap.source = QStringLiteral("Go usage API + local OpenCode statistics");
    const QString base = optionString("baseUrl", "https://opencode.ai/zen/go/v1");
    const QUrl url(base + "/usage");
    const QList<QPair<QByteArray, QByteArray>> headers = {
        {QByteArrayLiteral("Authorization"), QByteArrayLiteral("Bearer ") + token.toUtf8()},
        {QByteArrayLiteral("Accept"), QByteArrayLiteral("application/json")}};
    m_http.get(url, headers, 12000,
               [this, snap, base, token, triedFallback, done](const HttpResponse &resp) mutable {
                   if (resp.status == 401 || resp.status == 403) {
                       // If KWallet/key file contains a stale key, transparently try an existing
                       // authorized OpenCode CLI credential (auth.json / opencode.db, read-only).
                       if (!triedFallback) {
                           QString source;
                           const QString alt = existingSecret(&source);
                           if (!alt.isEmpty() && alt != token) {
                               ProviderSnapshot retry = baseSnapshot();
                               retry.details.append(QStringLiteral("Using existing OpenCode CLI authorization (%1) because the configured key was rejected")
                                                        .arg(source));
                               fetchUsage(alt, true, retry, done);
                               return;
                           }
                       }
                       snap.authStatus = resp.status == 401 ? "unauthorized" : "expired";
                       snap.connection = "error";
                       snap.error = resp.status == 401
                                        ? QStringLiteral("OpenCode Go rejected the API key (HTTP 401)")
                                        : QStringLiteral("OpenCode Go key has no subscription entitlement (HTTP 403)");
                       snap.confidence = "unavailable";
                       finishWithLocal(snap, done);
                       return;
                   }
                   if (!resp.ok()) {
                       snap.authStatus = "unknown";
                       snap.connection = "error";
                       snap.error = resp.error.isEmpty()
                                        ? QStringLiteral("OpenCode Go usage request failed (HTTP %1)").arg(resp.status)
                                        : resp.error;
                       snap.confidence = "unavailable";
                       finishWithLocal(snap, done);
                       return;
                   }
                   QString err;
                   if (!parseUsage(resp.json, snap.limits, err)) {
                       snap.connection = "degraded";
                       snap.error = QStringLiteral("Could not parse OpenCode Go usage: %1").arg(err);
                       snap.confidence = "unavailable";
                       finishWithLocal(snap, done);
                       return;
                   }
                   snap.authStatus = "authorized";
                   snap.connection = "online";
                   snap.confidence = "live";
                   snap.plan = optionString("planName");
                   if (snap.plan.isEmpty())
                       snap.plan = "OpenCode Go";
                   const QString modelsUrl = base + "/models";
                   const QList<QPair<QByteArray, QByteArray>> modelHeaders = {
                       {QByteArrayLiteral("Authorization"), QByteArrayLiteral("Bearer ") + token.toUtf8()},
                       {QByteArrayLiteral("Accept"), QByteArrayLiteral("application/json")}};
                   m_http.get(QUrl(modelsUrl), modelHeaders, 12000,
                              [this, snap, done](const HttpResponse &mresp) mutable {
                                  if (mresp.ok() && mresp.json.isObject()) {
                                      QStringList ids;
                                      for (const auto &v : mresp.json.object().value("data").toArray()) {
                                          const QString id = v.toObject().value("id").toString();
                                          if (!id.isEmpty())
                                              ids.append(id);
                                      }
                                      if (!ids.isEmpty()) {
                                          snap.details.append(QStringLiteral("Available models: ") + ids.join(", "));
                                          snap.extras.insert("availableModels", ids.size());
                                      }
                                  }
                                  finishWithLocal(snap, done);
                              });
               });
}

void OpenCodeGoProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
    snap.source = "Go usage API + local OpenCode statistics";
    const QString token = resolveSecret();
    if (token.isEmpty()) {
        snap.authStatus = "missing_key";
        snap.connection = "not_configured";
        snap.error = "OpenCode Go API key not configured";
        snap.confidence = "unavailable";
        markUnavailable(snap, "usage", QStringLiteral("OpenCode Go API key is not configured (set OPENCODE_GO_API_KEY, a key file, or store it in KWallet)"));
        finishWithLocal(snap, done);
        return;
    }
    fetchUsage(token, false, snap, done);
}

} // namespace aium
