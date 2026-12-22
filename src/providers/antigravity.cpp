#include "providers/providers.h"
#include "providers/helpers.h"
#include "core/detection.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

namespace aium {

AntigravityProvider::~AntigravityProvider()
{
    for (QProcess *p : findChildren<QProcess *>()) {
        if (p->state() != QProcess::NotRunning) {
            p->kill();
            p->waitForFinished(300);
        }
    }
}

Capability AntigravityProvider::declaredCapabilities() const
{
    Capability c;
    c.usage = true;
    c.remaining = true;
    c.reset = true;
    c.subscription = true;
    c.tokens = false;
    c.models = false;
    c.cost = false;
    c.balance = false;
    return c;
}

bool AntigravityProvider::parseUsage(const QByteArray &output, ProviderSnapshot &snap, QString &error, const QString &planName)
{
    const QJsonDocument doc = QJsonDocument::fromJson(output);
    if (doc.isObject()) {
        const QJsonObject root = doc.object();
        if (root.contains("error") && !root.value("error").isNull()) {
            error = QStringLiteral("Antigravity CLI returned an error");
            return false;
        }
        const QJsonObject cmd = root.value("command").toObject();
        if (cmd.value("name").toString() == "usage" || cmd.contains("data")) {
            const QJsonObject data = cmd.value("data").toObject();
            const QJsonArray groups = data.value("groups").toArray();
            for (const auto &gv : groups) {
                const QJsonObject g = gv.toObject();
                const QString groupName = g.value("name").toString("Antigravity");
                const QString groupDesc = g.value("description").toString();
                if (!groupDesc.isEmpty())
                    snap.details.append(groupName + QStringLiteral(": ") + groupDesc);
                for (const auto &bv : g.value("buckets").toArray()) {
                    const QJsonObject b = bv.toObject();
                    const double remainingFrac = b.value("remaining_fraction").toDouble(-1.0);
                    if (remainingFrac < 0)
                        continue;
                    const double remainingPct = qBound(0.0, remainingFrac * 100.0, 100.0);
                    const double usedPct = 100.0 - remainingPct;
                    const QString windowRaw = b.value("window").toString();
                    QString window = windowRaw == "5h" ? "rolling" : windowRaw;
                    if (window.isEmpty())
                        window = "custom";
                    const QString bucketId = b.value("id").toString(b.value("name").toString());
                    QString bucketName = b.value("name").toString("Limit");
                    bucketName.remove(QStringLiteral(" Remaining"));
                    if (window == "rolling") bucketName = QStringLiteral("5-hour limit");
                    else if (window == "weekly") bucketName = QStringLiteral("Weekly limit");
                    else if (window == "daily") bucketName = QStringLiteral("Daily limit");
                    else if (window == "monthly") bucketName = QStringLiteral("Monthly limit");
                    LimitInfo l = percentLimit("antigravity-" + groupName.toLower().replace(' ', '-') + "-" + bucketId,
                                               groupName + QStringLiteral(" — ") + bucketName,
                                               "subscription", window, usedPct,
                                               parseIso(b.value("reset_time").toString()),
                                               "Antigravity CLI", "high");
                    // Remaining fraction is reported directly: store it verbatim.
                    l.remaining = remainingPct;
                    l.used = usedPct;
                    l.percent = usedPct;
                    if (remainingPct <= 0.0)
                        l.note = QStringLiteral("limit exhausted");
                    snap.limits.append(l);
                }
            }
            if (!snap.limits.isEmpty()) {
                snap.subscription.source = "auto";
                snap.subscription.name = planName;
                snap.subscription.status = "active";
                snap.subscription.note = "Plan price and renewal date are not exposed by the Antigravity CLI";
                return true;
            }
        }
        // Older CLI versions print a plain text table inside "response".
        const QString text = root.value("response").toString();
        if (!text.isEmpty()) {
            bool any = false;
            for (const QString &line : text.split('\n', Qt::SkipEmptyParts)) {
                const QStringList parts = line.split('\t');
                if (parts.size() < 4)
                    continue;
                const QString group = parts.at(0).trimmed();
                const QString bucket = parts.at(1).trimmed();
                QString pctStr = parts.at(2).trimmed();
                pctStr.remove('%');
                bool ok = false;
                const double remainingPct = pctStr.toDouble(&ok);
                if (!ok)
                    continue;
                const double usedPct = 100.0 - remainingPct;
                const QString lower = bucket.toLower();
                const QString window = lower.contains("5") || lower.contains("five") ? "rolling"
                                       : lower.contains("week") ? "weekly"
                                       : lower.contains("day") ? "daily"
                                       : lower.contains("month") ? "monthly" : "custom";
                QString lowerSlug = lower; lowerSlug.replace(' ', '-');
                QString groupSlug = group.toLower(); groupSlug.replace(' ', '-');
                const QString id = "antigravity-" + groupSlug + "-" + lowerSlug;
                LimitInfo l = percentLimit(id, group + QStringLiteral(" — ") + bucket, "subscription",
                                           window, usedPct, parseIso(parts.at(3).trimmed()),
                                           "Antigravity CLI", "high");
                l.remaining = remainingPct;
                snap.limits.append(l);
                any = true;
            }
            if (any) {
                snap.subscription.source = "auto";
                snap.subscription.name = planName;
                snap.subscription.status = "active";
                snap.subscription.note = "Plan price and renewal date are not exposed by the Antigravity CLI";
                return true;
            }
        }
    }
    error = QStringLiteral("unrecognized Antigravity CLI usage output");
    return false;
}

void AntigravityProvider::fetch(Done done)
{
    ProviderSnapshot snap = baseSnapshot();
    snap.source = "Antigravity CLI (agy usage)";
    const QString cli = Detection::findAntigravityCli(optionString("cliPath"));
    if (cli.isEmpty()) {
        snap.authStatus = "missing_key";
        snap.connection = "not_configured";
        snap.error = "Antigravity CLI (agy) not found";
        snap.confidence = "unavailable";
        snap.extras.insert("missingComponent", "antigravity-cli");
        markUnavailable(snap, "usage", QStringLiteral("Required component not installed: Antigravity CLI (agy)"));
        done(snap);
        return;
    }
    snap.extras.insert("cliPath", cli);
    auto proc = new QProcess(this);
    auto timer = new QTimer(proc);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, proc, [proc]() {
        proc->kill();
    });
    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, proc, timer, snap, done](int code, QProcess::ExitStatus) mutable {
                timer->stop();
                const QByteArray out = proc->readAllStandardOutput();
                const QByteArray err = proc->readAllStandardError();
                proc->deleteLater();
                QString parseErr;
                if (code == 0 && parseUsage(out, snap, parseErr, optionString("planName", "Google Antigravity"))) {
                    snap.authStatus = "authorized";
                    snap.connection = "online";
                    snap.confidence = "live";
                } else {
                    const QString combined = QString::fromUtf8(err + out).toLower();
                    const bool authFailure = combined.contains("not logged in")
                                             || combined.contains("not signed in")
                                             || combined.contains("login required")
                                             || combined.contains("please log in")
                                             || combined.contains("please login")
                                             || combined.contains("unauthenticated")
                                             || combined.contains("unauthorized")
                                             || combined.contains("session expired")
                                             || combined.contains("token expired")
                                             || combined.contains("http 401")
                                             || combined.contains(" 401");
                    if (authFailure) {
                        snap.authStatus = combined.contains("expired") ? QStringLiteral("expired")
                                                                       : QStringLiteral("unauthorized");
                        snap.connection = QStringLiteral("error");
                        snap.error = QStringLiteral("Antigravity CLI is not signed in (run `agy login` or use Reconnect)");
                    } else {
                        snap.authStatus = QStringLiteral("unknown");
                        snap.connection = QStringLiteral("error");
                        snap.error = parseErr.isEmpty()
                                         ? QStringLiteral("Antigravity CLI failed (exit %1): %2")
                                               .arg(code).arg(QString::fromUtf8(err).trimmed().left(200))
                                         : parseErr;
                    }
                    snap.confidence = QStringLiteral("unavailable");
                }
                done(snap);
            });
    proc->start(cli, {"usage", "--json"});
    timer->start(25000);
}

} // namespace aium
