#include "providers/providers.h"
#include "providers/helpers.h"

#include <QAtomicInt>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>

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
    const QString conn = openReadOnly(dbPath);
    if (conn.isEmpty()) {
        error = QStringLiteral("cannot open Hermes state database read-only");
        return false;
    }
    bool anyUsage = false;
    double totalCost = 0.0;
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
            snap.inputTokens += m.inputTokens;
            snap.outputTokens += m.outputTokens;
            snap.cacheReadTokens += cache;
            snap.reasoningTokens += reasoning;
            snap.requests += m.requests;
            totalCost += m.cost;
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
                snap.models.append(m);
            anyUsage = true;
        }
        snap.hasTokens = anyUsage;
        snap.hasCosts = anyPositiveCost;
        snap.costCurrency = "USD";
        QJsonArray providersArr;
        for (auto it = byProvider.begin(); it != byProvider.end(); ++it) {
            QJsonObject o = it.value().toObject();
            o.insert("provider", it.key());
            providersArr.append(o);
        }
        snap.extras.insert("byProvider", providersArr);
        if (!anyPositiveCost)
            markUnavailable(snap, "costs", QStringLiteral("Hermes records $0.00 cost for subscription-backed routes; no billed cost available locally"));

        // Daily usage from session totals (per day and model).
        QSqlQuery dq(db);
        if (dq.exec("SELECT date(started_at,'unixepoch') AS d, COALESCE(model,'(unknown)'), "
                    "SUM(input_tokens), SUM(output_tokens), SUM(estimated_cost_usd), COUNT(*) "
                    "FROM sessions WHERE started_at IS NOT NULL "
                    "AND started_at >= strftime('%s','now','-89 days') GROUP BY d, model ORDER BY d")) {
            while (dq.next()) {
                DailyPoint dp;
                dp.date = QDate::fromString(dq.value(0).toString(), Qt::ISODate);
                dp.model = dq.value(1).toString();
                dp.inputTokens = dq.value(2).toLongLong();
                dp.outputTokens = dq.value(3).toLongLong();
                dp.cost = dq.value(4).toDouble();
                dp.requests = dq.value(5).toLongLong();
                dp.currency = "USD";
                snap.daily.append(dp);
            }
        }
        // Costs for today / last 7 days / current month from daily series.
        const QDate today = QDate::currentDate();
        const QDate weekStart = today.addDays(-6);
        const QDate monthStart(today.year(), today.month(), 1);
        for (const auto &dp : snap.daily) {
            if (dp.date == today)
                snap.costToday += dp.cost;
            if (dp.date >= weekStart)
                snap.costWeek += dp.cost;
            if (dp.date >= monthStart)
                snap.costMonth += dp.cost;
        }

        // Active sessions.
        QSqlQuery aq(db);
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        if (aq.exec(QStringLiteral("SELECT COUNT(*) FROM sessions WHERE ended_at IS NULL "
                                   "AND last_activity_at IS NOT NULL AND last_activity_at >= %1")
                        .arg(now - 900))) {
            if (aq.next())
                snap.extras.insert("activeAgents", aq.value(0).toInt());
        }

        // Usage by project (project_id from Hermes projects + cwd fallback).
        QHash<QString, QString> projectNames;
        const QString projectsDb = expandPath(optionString("projectsDb", "~/.hermes/projects.db"));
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
            snap.extras.insert("projects", arr);
        }
    }
    closeConn(conn);

    // Active Kanban tasks (running / in_progress).
    const QString kanbanDb = expandPath(optionString("kanbanDb", "~/.hermes/kanban.db"));
    if (QFileInfo::exists(kanbanDb)) {
        const QString kconn = openReadOnly(kanbanDb);
        if (!kconn.isEmpty()) {
            {
                QSqlDatabase kdb = QSqlDatabase::database(kconn, false);
                QSqlQuery kq(kdb);
                if (kq.exec("SELECT COUNT(*) FROM tasks WHERE status IN ('running','in_progress')")) {
                    if (kq.next())
                        snap.extras.insert("activeTasks", kq.value(0).toInt());
                }
            }
            closeConn(kconn);
        }
    }
    return true;
}

void HermesProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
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
