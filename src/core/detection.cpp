#include "core/detection.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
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

QString readOpenCodeAuthJson(QString *source)
{
    const QString path = dataHome() + "/opencode/auth.json";
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
    // Prefer the dedicated Go subscription entry, then the shared OpenCode entry.
    for (const QString &keyName : {QStringLiteral("opencode-go"), QStringLiteral("opencode")}) {
        const QJsonObject entry = obj.value(keyName).toObject();
        const QString key = entry.value("key").toString().trimmed();
        if (!key.isEmpty()) {
            if (source)
                *source = QStringLiteral("opencode-auth.json");
            return key;
        }
    }
    return {};
}

QString readOpenCodeDb(QString *source)
{
    const QString path = dataHome() + "/opencode/opencode.db";
    if (!QFileInfo::exists(path))
        return {};
    const QString conn = QStringLiteral("aium_detect_opencode_%1")
                             .arg(reinterpret_cast<quintptr>(&path));
    QString result;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
        db.setDatabaseName(path);
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=500"));
        if (!db.open()) {
            db = QSqlDatabase();
            QSqlDatabase::removeDatabase(conn);
            return {};
        }
        QSqlQuery q(db);
        if (q.exec(QStringLiteral(
                "SELECT integration_id, value FROM credential "
                "WHERE active = 1 AND integration_id IN ('opencode-go','opencode') "
                "ORDER BY CASE integration_id WHEN 'opencode-go' THEN 0 ELSE 1 END, time_updated DESC LIMIT 1"))) {
            if (q.next()) {
                const QJsonObject val = QJsonDocument::fromJson(q.value(1).toString().toUtf8()).object();
                result = val.value("key").toString().trimmed();
                if (!result.isEmpty() && source)
                    *source = QStringLiteral("opencode.db");
            }
        }
        db.close();
    }
    QSqlDatabase::removeDatabase(conn);
    return result;
}

QString opencodeKeyWithSource(QString *source)
{
    QString src;
    QString key = readOpenCodeAuthJson(&src);
    if (key.isEmpty())
        key = readOpenCodeDb(&src);
    if (source)
        *source = src;
    return key;
}
} // namespace

QString existingOpenCodeKey(QString *source)
{
    return opencodeKeyWithSource(source);
}

QString existingOpenCodeSource()
{
    QString source;
    const QString key = opencodeKeyWithSource(&source);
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
    const QString path = QDir::homePath() + "/.codex/auth.json";
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    return !o.isEmpty();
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

QJsonObject detectAll()
{
    QJsonObject o;
    const QString agy = findAntigravityCli();
    o.insert(QStringLiteral("antigravity"),
             QJsonObject{{QStringLiteral("cliFound"), !agy.isEmpty()},
                         {QStringLiteral("cliPath"), agy},
                         {QStringLiteral("installable"), true},
                         {QStringLiteral("component"), QStringLiteral("antigravity-cli")}});

    QString openCodeSource;
    const QString openCodeKey = opencodeKeyWithSource(&openCodeSource);
    o.insert(QStringLiteral("opencode-go"),
             QJsonObject{{QStringLiteral("existingAuth"), !openCodeKey.isEmpty()},
                         {QStringLiteral("existingSource"), openCodeSource},
                         {QStringLiteral("envPresent"), envPresent(QStringLiteral("OPENCODE_GO_API_KEY"))
                                                        || envPresent(QStringLiteral("OPENCODE_API_KEY"))}});

    const QString codexPath = QDir::homePath() + "/.codex/auth.json";
    o.insert(QStringLiteral("codex"),
             QJsonObject{{QStringLiteral("authFound"), codexAuthPresent()},
                         {QStringLiteral("authPath"), codexPath}});

    const QString claudePath = QDir::homePath() + "/.claude/.credentials.json";
    o.insert(QStringLiteral("claude-code"),
             QJsonObject{{QStringLiteral("authFound"), claudeAuthPresent()},
                         {QStringLiteral("authPath"), claudePath}});

    const QString hermesDb = QDir::homePath() + "/.hermes/state.db";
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
