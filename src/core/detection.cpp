#include "core/detection.h"
#include "core/codexauth.h"

#include <QAtomicInt>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QVariant>

namespace aium::Detection {

namespace {
QString dataHome()
{
    const QByteArray xdg = qgetenv("XDG_DATA_HOME");
    if (!xdg.isEmpty())
        return QString::fromLocal8Bit(xdg);
    return QDir::homePath() + "/.local/share";
}

QString expandHome(const QString &path)
{
    if (path.startsWith("~/"))
        return QDir::homePath() + path.mid(1);
    return path;
}

bool executableFile(const QString &path)
{
    const QFileInfo fi(path);
    return fi.exists() && fi.isFile() && fi.isExecutable();
}

// Extracts the safe bearer credential from an OpenCode credential value:
//   API key: {"type":"key","key":"..."}
//   OAuth:   {"type":"oauth","access":"...","refresh":"...","expires":<ms>}
// Only the key / current access token is returned; refresh tokens are never
// exposed by detection.
QString parseOpenCodeCredential(const QJsonObject &entry)
{
    const QString type = entry.value(QStringLiteral("type")).toString();
    if (type == QLatin1String("oauth") || entry.contains(QStringLiteral("access_token"))
        || (type.isEmpty() && entry.contains(QStringLiteral("access")))) {
        const QString access = entry.value(QStringLiteral("access")).toString().trimmed();
        if (!access.isEmpty())
            return access;
        return entry.value(QStringLiteral("access_token")).toString().trimmed();
    }
    const QString key = entry.value(QStringLiteral("key")).toString().trimmed();
    if (!key.isEmpty())
        return key;
    return entry.value(QStringLiteral("access")).toString().trimmed();
}

QVector<QString> readOpenCodeDb(QString *source)
{
    QVector<QString> result;
    const QString path = dataHome() + "/opencode/opencode.db";
    if (!QFileInfo::exists(path))
        return result;
    static QAtomicInt counter{0};
    const QString conn = QStringLiteral("aium_detect_opencode_%1")
                             .arg(counter.fetchAndAddRelaxed(1));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
        db.setDatabaseName(path);
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=500"));
        if (!db.open()) {
            db = QSqlDatabase();
            QSqlDatabase::removeDatabase(conn);
            return result;
        }
        QSqlQuery q(db);
        if (q.exec(QStringLiteral(
                "SELECT value FROM credential "
                "WHERE active = 1 AND integration_id IN ('opencode-go','opencode') "
                "ORDER BY CASE integration_id WHEN 'opencode-go' THEN 0 ELSE 1 END, time_updated DESC"))) {
            QSet<QString> seen;
            while (q.next()) {
                const QJsonObject val = QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object();
                const QString token = parseOpenCodeCredential(val);
                if (!token.isEmpty() && !seen.contains(token)) {
                    seen.insert(token);
                    result.append(token);
                    if (source)
                        *source = QStringLiteral("opencode.db");
                }
            }
        }
        db.close();
    }
    QSqlDatabase::removeDatabase(conn);
    return result;
}

QVector<QString> readOpenCodeAuthJson(QString *source)
{
    QVector<QString> result;
    const QString path = dataHome() + "/opencode/auth.json";
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return result;
    const QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
    // Prefer the dedicated Go subscription entry, then the shared OpenCode entry.
    for (const QString &keyName : {QStringLiteral("opencode-go"), QStringLiteral("opencode")}) {
        const QJsonObject entry = obj.value(keyName).toObject();
        const QString token = parseOpenCodeCredential(entry);
        if (!token.isEmpty()) {
            result.append(token);
            if (source)
                *source = QStringLiteral("opencode-auth.json");
        }
    }
    return result;
}
} // namespace

QVector<OpenCodeCredential> existingOpenCodeCandidates()
{
    QVector<OpenCodeCredential> out;
    QSet<QString> seen;
    auto add = [&](const QVector<QString> &values, const QString &source) {
        for (const QString &v : values) {
            if (v.isEmpty() || seen.contains(v))
                continue;
            seen.insert(v);
            out.append(OpenCodeCredential{v, source});
        }
    };
    // The live OpenCode v2 credential store must win over legacy auth.json:
    // v2 no longer updates auth.json, so an old key there can be stale.
    add(readOpenCodeDb(nullptr), QStringLiteral("opencode.db"));
    add(readOpenCodeAuthJson(nullptr), QStringLiteral("opencode-auth.json"));
    return out;
}

QString existingOpenCodeKey(QString *source)
{
    const QVector<OpenCodeCredential> candidates = existingOpenCodeCandidates();
    if (candidates.isEmpty())
        return {};
    if (source)
        *source = candidates.first().source;
    return candidates.first().value;
}

QString existingOpenCodeSource()
{
    QString source;
    const QString key = existingOpenCodeKey(&source);
    return key.isEmpty() ? QString() : source;
}

QString findAntigravityCli(const QString &explicitPath)
{
    QStringList candidates;
    if (!explicitPath.trimmed().isEmpty())
        candidates.append(expandHome(explicitPath.trimmed()));
    const QString inPath = QStandardPaths::findExecutable(QStringLiteral("agy"));
    if (!inPath.isEmpty())
        candidates.append(inPath);
    candidates << QDir::homePath() + "/.local/bin/agy"
               << QStringLiteral("/snap/bin/agy")
               << QStringLiteral("/snap/bin/antigravity-cli")
               << QDir::homePath() + "/.local/share/agy/bin/agy"
               << QDir::homePath() + "/snap/antigravity-cli/current/agy"
               << QStringLiteral("/usr/local/bin/agy")
               << QStringLiteral("/usr/bin/agy")
               << QStringLiteral("/opt/antigravity/bin/agy");
    // Also inspect the snap directory tree for the binary used by the snap.
    const QString snapCommon = QDir::homePath() + "/snap/antigravity-cli/common";
    if (QFileInfo::exists(snapCommon)) {
        const QString found = QStandardPaths::findExecutable(
            QStringLiteral("agy"), {snapCommon, snapCommon + "/bin", snapCommon + "/.local/bin"});
        if (!found.isEmpty())
            candidates.append(found);
    }
    for (const QString &c : candidates) {
        if (executableFile(c))
            return QDir::cleanPath(c);
    }
    return {};
}

bool codexAuthPresent()
{
    QJsonObject doc;
    if (!CodexAuth::loadAuthFile(CodexAuth::resolveAuthFile(), &doc))
        return false;
    CodexAuth::TokenInfo info;
    return CodexAuth::parseAuthDocument(doc, &info);
}

QJsonObject codexSessionInfo()
{
    const QString path = CodexAuth::resolveAuthFile();
    QJsonObject out{{QStringLiteral("authFound"), false},
                    {QStringLiteral("authPath"), path}};
    QJsonObject doc;
    CodexAuth::TokenInfo info;
    if (!QFileInfo::exists(path) || !CodexAuth::loadAuthFile(path, &doc)
        || !CodexAuth::parseAuthDocument(doc, &info))
        return out;
    const bool expired = info.expiresAt.isValid()
                         && info.expiresAt <= QDateTime::currentDateTimeUtc();
    out.insert(QStringLiteral("authFound"), true);
    out.insert(QStringLiteral("hasAccessToken"), !info.accessToken.isEmpty());
    out.insert(QStringLiteral("hasRefreshToken"), !info.refreshToken.isEmpty());
    out.insert(QStringLiteral("expired"), expired);
    if (!info.email.isEmpty())
        out.insert(QStringLiteral("email"), info.email);
    if (!info.planType.isEmpty())
        out.insert(QStringLiteral("plan"), CodexAuth::planDisplayName(info.planType));
    if (!info.authMode.isEmpty())
        out.insert(QStringLiteral("authMode"), info.authMode);
    if (info.expiresAt.isValid())
        out.insert(QStringLiteral("expiresAt"), info.expiresAt.toUTC().toString(Qt::ISODate));
    return out;
}

bool claudeAuthPresent()
{
    const QStringList paths = {
        QDir::homePath() + "/.claude/.credentials.json",
        QDir::homePath() + "/.claude.json",
    };
    for (const QString &p : paths) {
        if (QFileInfo::exists(p) && QFileInfo(p).size() > 2)
            return true;
    }
    return false;
}

bool envPresent(const QString &name)
{
    if (name.isEmpty())
        return false;
    return !qEnvironmentVariable(name.toUtf8().constData()).trimmed().isEmpty();
}

QJsonObject detectAll(const QString &hermesDbPath)
{
    QJsonObject o;
    const QString agy = findAntigravityCli();
    o.insert(QStringLiteral("antigravity"),
             QJsonObject{{QStringLiteral("cliFound"), !agy.isEmpty()},
                         {QStringLiteral("cliPath"), agy},
                         {QStringLiteral("installable"), true},
                         {QStringLiteral("component"), QStringLiteral("antigravity-cli")}});

    QString openCodeSource;
    const QVector<OpenCodeCredential> openCodeCandidates = existingOpenCodeCandidates();
    const QString openCodeKey = openCodeCandidates.isEmpty() ? QString() : openCodeCandidates.first().value;
    if (!openCodeCandidates.isEmpty())
        openCodeSource = openCodeCandidates.first().source;
    o.insert(QStringLiteral("opencode-go"),
             QJsonObject{{QStringLiteral("existingAuth"), !openCodeKey.isEmpty()},
                         {QStringLiteral("existingSource"), openCodeSource},
                         {QStringLiteral("existingCandidates"), openCodeCandidates.size()},
                         {QStringLiteral("envPresent"), envPresent(QStringLiteral("OPENCODE_GO_API_KEY"))
                                                        || envPresent(QStringLiteral("OPENCODE_API_KEY"))}});

    o.insert(QStringLiteral("codex"), codexSessionInfo());

    const QString claudePath = QDir::homePath() + "/.claude/.credentials.json";
    o.insert(QStringLiteral("claude-code"),
             QJsonObject{{QStringLiteral("authFound"), claudeAuthPresent()},
                         {QStringLiteral("authPath"), claudePath}});

    QString hermesDb = hermesDbPath.trimmed().isEmpty()
                           ? QDir::homePath() + "/.hermes/state.db"
                           : expandHome(hermesDbPath.trimmed());
    o.insert(QStringLiteral("hermes"),
             QJsonObject{{QStringLiteral("localDbFound"), QFileInfo::exists(hermesDb)},
                         {QStringLiteral("localDbPath"), hermesDb}});

    o.insert(QStringLiteral("openrouter"),
             QJsonObject{{QStringLiteral("envPresent"), envPresent(QStringLiteral("OPENROUTER_API_KEY"))}});
    o.insert(QStringLiteral("github-copilot"),
             QJsonObject{{QStringLiteral("envPresent"), envPresent(QStringLiteral("GH_TOKEN"))
                                                        || envPresent(QStringLiteral("GITHUB_TOKEN"))}});
    o.insert(QStringLiteral("deepseek"),
             QJsonObject{{QStringLiteral("envPresent"), envPresent(QStringLiteral("DEEPSEEK_API_KEY"))}});
    o.insert(QStringLiteral("openai"),
             QJsonObject{{QStringLiteral("envPresent"), envPresent(QStringLiteral("OPENAI_ADMIN_KEY"))}});
    o.insert(QStringLiteral("anthropic"),
             QJsonObject{{QStringLiteral("envPresent"), envPresent(QStringLiteral("ANTHROPIC_ADMIN_KEY"))}});
    o.insert(QStringLiteral("gemini"),
             QJsonObject{{QStringLiteral("usageApi"), false}});
    return o;
}

} // namespace aium::Detection