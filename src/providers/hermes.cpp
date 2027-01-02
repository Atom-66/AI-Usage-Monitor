#include "providers/providers.h"
#include "providers/helpers.h"
#include "providers/localstats.h"
#include "core/secretstore.h"

#include <QAtomicInt>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QSharedPointer>

namespace aium {

namespace {
QString openReadOnly(const QString &path)
{
    static QAtomicInt counter{100};
    const QString conn = QStringLiteral("aium_hermes_%1").arg(counter.fetchAndAddRelaxed(1));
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

void closeConn(const QString &conn)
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


namespace {

QJsonObject parseHermesTokenSet(const QString &secret, bool *isJson)
{
    *isJson = false;
    const QString trimmed = secret.trimmed();
    if (!trimmed.startsWith('{'))
        return {};
    const QJsonObject obj = QJsonDocument::fromJson(trimmed.toUtf8()).object();
    if (obj.isEmpty() || !obj.contains("access_token"))
        return {};
    *isJson = true;
    return obj;
}

} // namespace

Capability HermesProvider::declaredCapabilities() const
{
    Capability c;
    c.tokens = true;
    c.models = true;
    c.cost = true;
    c.usage = false;
    c.remaining = false;
    c.reset = false;
    c.subscription = false;
    c.balance = false;
    c.budgets = true;
    return c;
}

bool HermesProvider::readLocalStats(const QString &dbPath, ProviderSnapshot &snap, QString &error) const
{
    if (!QFileInfo::exists(dbPath)) {
        error = QStringLiteral("Hermes state database not found at %1").arg(dbPath);
        return false;
    }
    const QString projectsDb = expandPath(optionString("projectsDb", "~/.hermes/projects.db"));
    const QString signature = localstats::combineSignatures(
        {localstats::databaseSignature(dbPath), localstats::databaseSignature(projectsDb)});
    const QString cacheKey = QStringLiteral("hermes:") + dbPath;
    ProviderSnapshot cached;
    if (localstats::lookupSnapshot(cacheKey, signature, cached)) {
        // Heavy GROUP BY aggregations unchanged: reuse cached result.
        localstats::mergeSnapshot(snap, cached);
    } else {
        const QString conn = openReadOnly(dbPath);
        if (conn.isEmpty()) {
            error = QStringLiteral("cannot open Hermes state database read-only");
            return false;
        }
        ProviderSnapshot local;
        bool anyUsage = false;
        bool anyPositiveCost = false;
        {
            QSqlDatabase db = QSqlDatabase::database(conn, false);
            QSqlQuery q(db);
            if (!q.exec("SELECT model, billing_provider, SUM(input_tokens), SUM(output_tokens), "
                        "SUM(cache_read_tokens), SUM(reasoning_tokens), SUM(estimated_cost_usd), "
                        "SUM(actual_cost_usd), SUM(api_call_count) "
                        "FROM session_model_usage GROUP BY model, billing_provider ORDER BY "
                        "SUM(input_tokens)+SUM(output_tokens) DESC")) {
                error = q.lastError().text();
                closeConn(conn);
                return false;
            }
            QJsonObject byProvider;
            while (q.next()) {
                ModelUsage m;
                m.model = q.value(0).toString();
                if (m.model.isEmpty())
                    m.model = QStringLiteral("(unknown)");
                const QString provider = q.value(1).toString();
                m.inputTokens = q.value(2).toLongLong();
                m.outputTokens = q.value(3).toLongLong();
                const qint64 cache = q.value(4).toLongLong();
                const qint64 reasoning = q.value(5).toLongLong();
                const double est = q.value(6).toDouble();
                const double actual = q.value(7).toDouble();
                m.requests = q.value(8).toLongLong();
                m.cost = actual > 0 ? actual : est;
                m.currency = "USD";
                local.inputTokens += m.inputTokens;
                local.outputTokens += m.outputTokens;
                local.cacheReadTokens += cache;
                local.reasoningTokens += reasoning;
                local.requests += m.requests;
                if (m.cost > 0)
                    anyPositiveCost = true;
                if (!provider.isEmpty()) {
                    QJsonObject p = byProvider.value(provider).toObject();
                    p.insert("inputTokens", p.value("inputTokens").toDouble() + m.inputTokens);
                    p.insert("outputTokens", p.value("outputTokens").toDouble() + m.outputTokens);
                    p.insert("requests", p.value("requests").toDouble() + m.requests);
                    p.insert("cost", p.value("cost").toDouble() + m.cost);
                    byProvider.insert(provider, p);
                }
                if (!m.model.isEmpty() && m.model != "(unknown)")
                    local.models.append(m);
                anyUsage = true;
            }
            local.hasTokens = anyUsage;
            local.hasCosts = anyPositiveCost;
            local.costCurrency = "USD";
            QJsonArray providersArr;
            for (auto it = byProvider.begin(); it != byProvider.end(); ++it) {
                QJsonObject o = it.value().toObject();
                o.insert("provider", it.key());
                providersArr.append(o);
            }
            local.extras.insert("byProvider", providersArr);
            if (!anyPositiveCost)
                markUnavailable(local, "costs", QStringLiteral("Hermes records $0.00 cost for subscription-backed routes; no billed cost available locally"));

            // Daily usage from session totals (per day and model). Use the
            // recorded actual cost when present, falling back to the estimate.
            QSqlQuery dq(db);
            const QString dailySql =
                QStringLiteral("SELECT date(started_at,'unixepoch') AS d, COALESCE(model,'(unknown)'), "
                               "SUM(input_tokens), SUM(output_tokens), "
                               "SUM(CASE WHEN COALESCE(actual_cost_usd,0) > 0 THEN actual_cost_usd "
                               "ELSE COALESCE(estimated_cost_usd,0) END), COUNT(*) "
                               "FROM sessions WHERE started_at IS NOT NULL ");
            const QString dailyTail = QStringLiteral(" AND started_at >= strftime('%s','now','-89 days') "
                                                     "GROUP BY d, model ORDER BY d");
            bool dailyOk = dq.exec(dailySql + dailyTail);
            if (!dailyOk) {
                // Older schemas lack actual_cost_usd: fall back to estimates.
                dailyOk = dq.exec(QStringLiteral("SELECT date(started_at,'unixepoch') AS d, COALESCE(model,'(unknown)'), "
                                                 "SUM(input_tokens), SUM(output_tokens), "
                                                 "SUM(COALESCE(estimated_cost_usd,0)), COUNT(*) "
                                                 "FROM sessions WHERE started_at IS NOT NULL ") + dailyTail);
            }
            if (dailyOk) {
                while (dq.next()) {
                    DailyPoint dp;
                    dp.date = QDate::fromString(dq.value(0).toString(), Qt::ISODate);
                    dp.model = dq.value(1).toString();
                    dp.inputTokens = dq.value(2).toLongLong();
                    dp.outputTokens = dq.value(3).toLongLong();
                    dp.cost = dq.value(4).toDouble();
                    dp.requests = dq.value(5).toLongLong();
                    dp.currency = "USD";
                    local.daily.append(dp);
                }
            }

            // Usage by project (project_id from Hermes projects + cwd fallback).
            QHash<QString, QString> projectNames;
            if (QFileInfo::exists(projectsDb)) {
                const QString pconn = openReadOnly(projectsDb);
                if (!pconn.isEmpty()) {
                    {
                        QSqlDatabase pdb = QSqlDatabase::database(pconn, false);
                        QSqlQuery pq(pdb);
                        if (pq.exec("SELECT id, name FROM projects")) {
                            while (pq.next())
                                projectNames.insert(pq.value(0).toString(), pq.value(1).toString());
                        }
                    }
                    closeConn(pconn);
                }
            }
            QSqlQuery pq2(db);
            if (pq2.exec("SELECT s.project_id, s.cwd, s.git_repo_root, "
                         "SUM(u.input_tokens), SUM(u.output_tokens), SUM(u.estimated_cost_usd) "
                         "FROM session_model_usage u JOIN sessions s ON s.id = u.session_id "
                         "GROUP BY s.project_id, s.cwd, s.git_repo_root ORDER BY SUM(u.input_tokens)+SUM(u.output_tokens) DESC")) {
                struct P { QString name; qint64 tokens = 0; double cost = 0; };
                QMap<QString, P> projects;
                while (pq2.next()) {
                    QString name = projectNames.value(pq2.value(0).toString());
                    if (name.isEmpty()) {
                        const QString cwd = pq2.value(1).toString();
                        const QString repo = pq2.value(2).toString();
                        name = !repo.isEmpty() ? QFileInfo(repo).fileName()
                                               : (!cwd.isEmpty() ? QFileInfo(cwd).fileName() : QStringLiteral("(unknown)"));
                    }
                    P &p = projects[name];
                    p.name = name;
                    p.tokens += pq2.value(3).toLongLong() + pq2.value(4).toLongLong();
                    p.cost += pq2.value(5).toDouble();
                }
                QJsonArray arr;
                for (auto it = projects.begin(); it != projects.end(); ++it) {
                    arr.append(QJsonObject{{"name", it->name}, {"tokens", double(it->tokens)}, {"cost", it->cost}});
                }
                local.extras.insert("projects", arr);
            }
        }
        closeConn(conn);
        localstats::storeSnapshot(cacheKey, signature, local);
        localstats::mergeSnapshot(snap, local);
    }

    // Cheap time-dependent values are always recomputed.
    const QDate today = QDate::currentDate();
    const QDate weekStart = today.addDays(-6);
    const QDate monthStart(today.year(), today.month(), 1);
    snap.costToday = 0.0;
    snap.costWeek = 0.0;
    snap.costMonth = 0.0;
    for (const auto &dp : snap.daily) {
        if (dp.date == today)
            snap.costToday += dp.cost;
        if (dp.date >= weekStart)
            snap.costWeek += dp.cost;
        if (dp.date >= monthStart)
            snap.costMonth += dp.cost;
    }

    // Active sessions (cheap indexed count).
    const QString conn = openReadOnly(dbPath);
    if (!conn.isEmpty()) {
        {
            QSqlDatabase db = QSqlDatabase::database(conn, false);
            QSqlQuery aq(db);
            const qint64 now = QDateTime::currentSecsSinceEpoch();
            if (aq.exec(QStringLiteral("SELECT COUNT(*) FROM sessions WHERE ended_at IS NULL "
                                       "AND last_activity_at IS NOT NULL AND last_activity_at >= %1")
                            .arg(now - 900))) {
                if (aq.next())
                    snap.extras.insert("activeAgents", aq.value(0).toInt());
            }
        }
        closeConn(conn);
    }

    // Active Kanban tasks (running / in_progress) across the legacy database
    // and every current board database. Missing or damaged databases are
    // skipped read-only; task contents are never exposed.
    const QString kanbanDb = expandPath(optionString("kanbanDb", "~/.hermes/kanban.db"));
    QString boardsDir = optionString("kanbanBoardsDir").trimmed();
    if (boardsDir.isEmpty())
        boardsDir = QFileInfo(kanbanDb).absolutePath() + "/kanban/boards";
    boardsDir = expandPath(boardsDir);
    QStringList kanbanDbs{kanbanDb};
    const QDir boardsRoot(boardsDir);
    if (boardsRoot.exists()) {
        const QFileInfoList entries = boardsRoot.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo &entry : entries)
            kanbanDbs.append(entry.absoluteFilePath() + "/kanban.db");
    }
    QSet<QString> seenKanbanDbs;
    int activeTasks = 0;
    bool anyKanbanDb = false;
    for (const QString &path : kanbanDbs) {
        if (path.trimmed().isEmpty() || !QFileInfo::exists(path))
            continue;
        const QString canonical = QFileInfo(path).canonicalFilePath().isEmpty()
                                      ? QFileInfo(path).absoluteFilePath()
                                      : QFileInfo(path).canonicalFilePath();
        if (seenKanbanDbs.contains(canonical))
            continue;
        seenKanbanDbs.insert(canonical);
        const QString kconn = openReadOnly(path);
        if (kconn.isEmpty())
            continue;
        {
            QSqlDatabase kdb = QSqlDatabase::database(kconn, false);
            QSqlQuery kq(kdb);
            if (kq.exec(QStringLiteral("SELECT COUNT(*) FROM tasks WHERE status IN ('running','in_progress')"))) {
                if (kq.next()) {
                    activeTasks += kq.value(0).toInt();
                    anyKanbanDb = true;
                }
            }
        }
        closeConn(kconn);
    }
    if (anyKanbanDb)
        snap.extras.insert("activeTasks", activeTasks);
    return true;
}

void HermesProvider::applyRemoteStatus(const QJsonObject &status, ProviderSnapshot &snap)
{
    if (status.isEmpty())
        return;
    const QString version = status.value("version").toString();
    if (!version.isEmpty())
        snap.details.append(QStringLiteral("Hermes version: %1").arg(version));
    if (status.value("gateway_running").isBool())
        snap.details.append(QStringLiteral("Gateway: %1").arg(status.value("gateway_running").toBool() ? "running" : "stopped"));
    const int activeAgents = status.value("active_agents").toInt(0);
    const int activeSessions = status.value("active_sessions").toInt(0);
    snap.extras.insert("activeAgents", activeAgents);
    snap.extras.insert("activeSessions", activeSessions);
    snap.details.append(QStringLiteral("Active agents: %1 • Active sessions: %2").arg(activeAgents).arg(activeSessions));
}

void HermesProvider::parseRemoteAnalytics(const QJsonObject &root, ProviderSnapshot &snap)
{
    const QJsonObject totals = root.value("totals").toObject();
    qint64 totalIn = qint64(totals.value("total_input").toDouble());
    qint64 totalOut = qint64(totals.value("total_output").toDouble());
    qint64 totalCache = qint64(totals.value("total_cache_read").toDouble());
    qint64 totalReason = qint64(totals.value("total_reasoning").toDouble());
    qint64 totalRequests = qint64(totals.value("total_api_calls").toDouble());
    const qint64 totalSessions = qint64(totals.value("total_sessions").toDouble());
    if (totalIn == 0 && totalOut == 0 && root.value("daily").toArray().isEmpty()) {
        // Tolerate implementations returning only daily/by_model arrays.
        for (const auto &v : root.value("daily").toArray()) {
            const QJsonObject d = v.toObject();
            totalIn += qint64(d.value("input_tokens").toDouble());
            totalOut += qint64(d.value("output_tokens").toDouble());
            totalCache += qint64(d.value("cache_read_tokens").toDouble());
            totalReason += qint64(d.value("reasoning_tokens").toDouble());
            totalRequests += qint64(d.value("api_calls").toDouble());
        }
    }
    snap.inputTokens = totalIn;
    snap.outputTokens = totalOut;
    snap.cacheReadTokens = totalCache;
    snap.reasoningTokens = totalReason;
    snap.requests = totalRequests;
    snap.hasTokens = totalIn > 0 || totalOut > 0 || totalCache > 0 || totalReason > 0;
    if (totalSessions > 0)
        snap.extras.insert("totalSessions", double(totalSessions));
    if (totalSessions > 0)
        snap.details.append(QStringLiteral("Sessions in period: %1").arg(totalSessions));

    bool anyCost = false;
    for (const auto &v : root.value("daily").toArray()) {
        const QJsonObject d = v.toObject();
        DailyPoint p;
        p.date = QDate::fromString(d.value("day").toString(), Qt::ISODate);
        if (!p.date.isValid())
            continue;
        p.model = QStringLiteral("*");
        p.inputTokens = qint64(d.value("input_tokens").toDouble());
        p.outputTokens = qint64(d.value("output_tokens").toDouble());
        const double actual = d.value("actual_cost").toDouble();
        const double estimated = d.value("estimated_cost").toDouble();
        p.cost = actual > 0 ? actual : estimated;
        if (p.cost > 0)
            anyCost = true;
        p.requests = qint64(d.value("api_calls").toDouble());
        p.currency = "USD";
        snap.daily.append(p);
    }

    QMap<QString, ModelUsage> models;
    QJsonObject byProvider;
    for (const auto &v : root.value("by_model").toArray()) {
        const QJsonObject m = v.toObject();
        const QString name = m.value("model").toString(QStringLiteral("(unknown)"));
        const QString provider = m.value("billing_provider").toString();
        ModelUsage &mu = models[name];
        mu.model = provider.isEmpty() ? name : (name + QStringLiteral(" · ") + provider);
        mu.inputTokens += qint64(m.value("input_tokens").toDouble());
        mu.outputTokens += qint64(m.value("output_tokens").toDouble());
        mu.requests += qint64(m.value("api_calls").toDouble(m.value("sessions").toDouble()));
        const double actual = m.value("actual_cost").toDouble();
        const double estimated = m.value("estimated_cost").toDouble();
        const double cost = actual > 0 ? actual : estimated;
        mu.cost += cost;
        mu.currency = "USD";
        if (cost > 0)
            anyCost = true;
        if (!provider.isEmpty()) {
            QJsonObject pObj = byProvider.value(provider).toObject();
            pObj.insert("provider", provider);
            pObj.insert("inputTokens", pObj.value("inputTokens").toDouble() + m.value("input_tokens").toDouble());
            pObj.insert("outputTokens", pObj.value("outputTokens").toDouble() + m.value("output_tokens").toDouble());
            pObj.insert("requests", pObj.value("requests").toDouble() + m.value("api_calls").toDouble(m.value("sessions").toDouble()));
            pObj.insert("cost", pObj.value("cost").toDouble() + cost);
            byProvider.insert(provider, pObj);
        }
    }
    for (auto it = models.begin(); it != models.end(); ++it) {
        if (it.value().inputTokens > 0 || it.value().outputTokens > 0 || it.value().requests > 0)
            snap.models.append(it.value());
    }
    QJsonArray provArr;
    for (auto it = byProvider.begin(); it != byProvider.end(); ++it)
        provArr.append(it.value());
    snap.extras.insert("byProvider", provArr);

    snap.hasCosts = anyCost;
    snap.costCurrency = "USD";
    const QDate today = QDate::currentDate();
    const QDate weekStart = today.addDays(-6);
    const QDate monthStart(today.year(), today.month(), 1);
    for (const auto &d : snap.daily) {
        if (d.date == today)
            snap.costToday += d.cost;
        if (d.date >= weekStart)
            snap.costWeek += d.cost;
        if (d.date >= monthStart)
            snap.costMonth += d.cost;
    }
    if (!anyCost)
        snap.unavailable.append(QStringLiteral("costs: Hermes API reports no billed cost for the selected period"));
}

bool HermesProvider::saveTokenSet(const QJsonObject &tokenSet, QString *error)
{
    if (error)
        error->clear();
    if (!m_secrets || m_config.secretKey.isEmpty())
        return true;
    QString saveError;
    if (!m_secrets->set(m_config.secretKey, QString::fromUtf8(QJsonDocument(tokenSet).toJson(QJsonDocument::Compact)),
                        &saveError)) {
        if (error)
            *error = saveError.isEmpty() ? QStringLiteral("secret storage rejected the refreshed session")
                                         : saveError;
        return false;
    }
    return true;
}

void HermesProvider::refreshRemote(const QString &base, const QJsonObject &tokenSet,
                                   ProviderSnapshot snap, Done done)
{
    const QString refreshToken = tokenSet.value("refresh_token").toString();
    if (refreshToken.isEmpty()) {
        snap.authStatus = "expired";
        snap.connection = "error";
        snap.error = QStringLiteral("Hermes session expired — sign in again");
        snap.confidence = "unavailable";
        done(snap);
        return;
    }
    const QJsonObject body{{"refresh_token", refreshToken},
                           {"provider", tokenSet.value("provider").toString()}};
    m_http.postJson(QUrl(base + QStringLiteral("/auth/native/refresh")),
                    {{"Accept", "application/json"}, {"Content-Type", "application/json"}},
                    QJsonDocument(body), 12000,
                    [this, base, tokenSet, snap, done](const HttpResponse &resp) mutable {
                        if (resp.ok() && resp.json.isObject()) {
                            QJsonObject updated = tokenSet;
                            const QJsonObject o = resp.json.object();
                            if (o.contains("access_token"))
                                updated.insert("access_token", o.value("access_token").toString());
                            if (o.contains("refresh_token") && !o.value("refresh_token").toString().isEmpty())
                                updated.insert("refresh_token", o.value("refresh_token").toString());
                            if (o.contains("expires_at"))
                                updated.insert("expires_at", o.value("expires_at"));
                            if (o.contains("provider"))
                                updated.insert("provider", o.value("provider").toString());
                            QString saveError;
                            if (!saveTokenSet(updated, &saveError)) {
                                // The server already rotated the token set; continuing with an
                                // unsaved session would silently break the next refresh.
                                snap.authStatus = QStringLiteral("unknown");
                                snap.connection = QStringLiteral("error");
                                snap.confidence = QStringLiteral("unavailable");
                                snap.error = QStringLiteral("Refreshed Hermes session could not be saved to the secret store: %1")
                                                 .arg(saveError.isEmpty()
                                                          ? QStringLiteral("no secure secret storage available")
                                                          : saveError);
                                snap.details.append(snap.error);
                                done(snap);
                                return;
                            }
                            requestRemote(base, updated.value("access_token").toString(), updated,
                                          true, true, snap, done);
                        } else {
                            QString errCode;
                            if (resp.json.isObject()) {
                                const QJsonObject o = resp.json.object();
                                errCode = o.value("error").toString();
                                if (errCode.isEmpty() && o.value("error").isObject())
                                    errCode = o.value("error").toObject().value("code").toString();
                                if (errCode.isEmpty())
                                    errCode = o.value("error_code").toString();
                            }
                            const bool permanent = resp.status == 401 || resp.status == 403
                                                   || (resp.status == 400
                                                       && (errCode == "invalid_grant"
                                                           || errCode.startsWith("refresh_token_")));
                            if (permanent) {
                                snap.authStatus = "expired";
                                snap.connection = "error";
                                snap.error = QStringLiteral("Hermes session expired — sign in again");
                            } else {
                                // Network/5xx/429 failures are transient, not proof of an expired session.
                                snap.authStatus = "unknown";
                                snap.connection = "error";
                                if (resp.status == 429) {
                                    snap.error = QStringLiteral("Hermes sign-in service is rate-limited (HTTP 429); retry later");
                                    snap.retryAfterSeconds = resp.retryAfterSeconds;
                                }
                                else if (resp.status >= 500)
                                    snap.error = QStringLiteral("Hermes sign-in service is temporarily unavailable (HTTP %1)").arg(resp.status);
                                else if (resp.status == 0 && !resp.error.isEmpty())
                                    snap.error = QStringLiteral("Could not reach Hermes sign-in service: ") + resp.error;
                                else
                                    snap.error = QStringLiteral("Could not refresh Hermes session (HTTP %1)").arg(resp.status);
                            }
                            snap.confidence = "unavailable";
                            done(snap);
                        }
                    });
}

void HermesProvider::requestRemote(const QString &base, const QString &accessToken,
                                   const QJsonObject &tokenSet, bool jsonToken, bool retried,
                                   ProviderSnapshot snap, Done done)
{
    snap.source = QStringLiteral("Hermes Agent API (read-only)");
    QList<QPair<QByteArray, QByteArray>> headers = {{"Accept", "application/json"}};
    if (!accessToken.isEmpty()) {
        headers.append({"Authorization", "Bearer " + accessToken.toUtf8()});
        headers.append({"X-Hermes-Session-Token", accessToken.toUtf8()});
    }

    struct State {
        ProviderSnapshot snap;
        int pending = 2;
        bool analyticsOk = false;
        bool statusOk = false;
        int analyticsStatus = 0;
        QString analyticsError;
        QJsonObject statusPayload;
    };
    auto st = QSharedPointer<State>::create();
    st->snap = snap;
    auto finishIfDone = [this, st, base, tokenSet, jsonToken, retried, done, accessToken]() {
        if (--st->pending > 0)
            return;
        ProviderSnapshot out = st->snap;
        if (st->statusOk)
            HermesProvider::applyRemoteStatus(st->statusPayload, out);
        if (st->analyticsOk) {
            out.authStatus = "authorized";
            out.connection = "online";
            out.confidence = "live";
            out.error.clear();
            done(out);
            return;
        }
        // A native PKCE token set can be refreshed once and the request retried.
        if (!retried && jsonToken && !tokenSet.value("refresh_token").toString().isEmpty()
            && (st->analyticsStatus == 401 || st->analyticsStatus == 403)) {
            refreshRemote(base, tokenSet, out, done);
            return;
        }
        out.confidence = "unavailable";
        out.connection = "error";
        if (st->analyticsStatus == 401 || st->analyticsStatus == 403) {
            out.authStatus = "unauthorized";
            out.error = QStringLiteral("Hermes dashboard requires sign-in or a valid session token (HTTP %1)").arg(st->analyticsStatus);
        } else if (!st->analyticsError.isEmpty()) {
            out.authStatus = "unknown";
            out.error = st->analyticsError;
        }
        done(out);
    };

    m_http.get(QUrl(base + QStringLiteral("/api/analytics/usage?days=30")), headers, 12000,
               [st, finishIfDone](const HttpResponse &resp) mutable {
                   st->analyticsStatus = resp.status;
                   if (resp.ok() && resp.json.isObject()) {
                       st->analyticsOk = true;
                       HermesProvider::parseRemoteAnalytics(resp.json.object(), st->snap);
                   } else if (resp.error.isEmpty()) {
                       st->analyticsError = QStringLiteral("Hermes API request failed (HTTP %1)").arg(resp.status);
                   } else {
                       st->analyticsError = QStringLiteral("Cannot reach Hermes server: %1").arg(resp.error);
                   }
                   finishIfDone();
               });
    m_http.get(QUrl(base + QStringLiteral("/api/status")), {}, 8000,
               [st, finishIfDone](const HttpResponse &resp) mutable {
                   if (resp.ok() && resp.json.isObject()) {
                       st->statusOk = true;
                       st->statusPayload = resp.json.object();
                   }
                   finishIfDone();
               });
}

void HermesProvider::fetchRemote(const QString &baseUrl, const QString &token, ProviderSnapshot snap, Done done)
{
    QString base = baseUrl.trimmed();
    while (base.endsWith('/'))
        base.chop(1);
    snap.source = QStringLiteral("Hermes Agent API (read-only)");
    const QUrl parsedBase(base);
    bool allowed = parsedBase.isValid() && parsedBase.scheme() == QLatin1String("https");
    if (!allowed && parsedBase.scheme() == QLatin1String("http")) {
        const QString h = parsedBase.host().toLower();
        allowed = h == "localhost" || h == "::1" || h.startsWith("127.")
                  || h.startsWith("192.168.") || h.startsWith("10.");
        if (h.startsWith("172.")) {
            bool ok = false;
            const int second = h.section('.', 1, 1).toInt(&ok);
            allowed = ok && second >= 16 && second <= 31;
        }
    }
    if (!allowed) {
        snap.authStatus = "unknown";
        snap.connection = "error";
        snap.error = QStringLiteral("Hermes server URL must use https:// (http is allowed only for localhost/private LAN)");
        snap.confidence = "unavailable";
        done(snap);
        return;
    }
    bool isJson = false;
    const QJsonObject tokenSet = parseHermesTokenSet(token, &isJson);
    if (isJson) {
        const qint64 expiresAt = qint64(tokenSet.value("expires_at").toDouble(0));
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        if ((expiresAt > 0 && expiresAt <= now + 60) && !tokenSet.value("refresh_token").toString().isEmpty()) {
            refreshRemote(base, tokenSet, snap, done);
            return;
        }
        requestRemote(base, tokenSet.value("access_token").toString(), tokenSet, true, false, snap, done);
        return;
    }
    // Raw pasted token (for gateways configured to accept a session token).
    requestRemote(base, token.trimmed(), {}, false, false, snap, done);
}

void HermesProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
    const QString baseUrl = optionString("baseUrl").trimmed();
    if (!baseUrl.isEmpty()) {
        const QString token = resolveSecret().trimmed();
        fetchRemote(baseUrl, token, snap, done);
        return;
    }
    snap.source = "Local Hermes state database";
    const QString dbPath = expandPath(optionString("dbPath", "~/.hermes/state.db"));
    QString err;
    if (readLocalStats(dbPath, snap, err)) {
        snap.authStatus = "authorized";
        snap.connection = "online";
        snap.confidence = "local";
        const int activeAgents = snap.extras.value("activeAgents").toInt();
        const int activeTasks = snap.extras.value("activeTasks").toInt();
        if (snap.extras.contains("activeAgents") || snap.extras.contains("activeTasks"))
            snap.details.append(QStringLiteral("Active agents: %1 • Active tasks: %2")
                                    .arg(activeAgents).arg(activeTasks));
        for (const auto &v : snap.extras.value("projects").toArray()) {
            const QJsonObject p = v.toObject();
            snap.details.append(QStringLiteral("Project %1: %2 tokens")
                                    .arg(p.value("name").toString())
                                    .arg(qint64(p.value("tokens").toDouble())));
        }
    } else {
        snap.authStatus = "missing_key";
        snap.connection = "not_configured";
        snap.error = err;
        snap.confidence = "unavailable";
        markUnavailable(snap, "usage", err);
    }
    done(snap);
}

} // namespace aium
