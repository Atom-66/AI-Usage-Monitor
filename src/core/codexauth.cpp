#include "core/codexauth.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonValue>
#include <QSaveFile>
#include <QUrlQuery>

#ifndef Q_OS_UNIX
#include <QFileInfo>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace aium::CodexAuth {

namespace {

QString scalarString(const QJsonValue &v)
{
    if (v.isString())
        return v.toString();
    if (v.isObject()) {
        const QJsonObject o = v.toObject();
        for (const char *key : {"known", "raw", "value", "type", "name"}) {
            const QString s = o.value(QLatin1String(key)).toString();
            if (!s.isEmpty())
                return s;
        }
        if (o.size() == 1)
            return o.begin().value().toString();
    }
    return {};
}

QJsonObject authClaims(const QJsonObject &claims)
{
    return claims.value(QStringLiteral("https://api.openai.com/auth")).toObject();
}

QString emailFromClaims(const QJsonObject &claims)
{
    const QString email = scalarString(claims.value(QStringLiteral("email")));
    if (!email.isEmpty())
        return email;
    const QJsonObject profile = claims.value(QStringLiteral("https://api.openai.com/profile")).toObject();
    return scalarString(profile.value(QStringLiteral("email")));
}

QString accountIdFromClaims(const QJsonObject &claims)
{
    const QJsonObject auth = authClaims(claims);
    for (const char *key : {"chatgpt_account_id", "account_id"}) {
        const QString id = scalarString(auth.value(QLatin1String(key)));
        if (!id.isEmpty())
            return id;
    }
    const QString top = scalarString(claims.value(QStringLiteral("chatgpt_account_id")));
    return top;
}

QString planFromClaims(const QJsonObject &claims)
{
    const QJsonObject auth = authClaims(claims);
    for (const char *key : {"chatgpt_plan_type", "plan_type"}) {
        const QString plan = scalarString(auth.value(QLatin1String(key)));
        if (!plan.isEmpty())
            return plan;
    }
    return scalarString(claims.value(QStringLiteral("chatgpt_plan_type")));
}

QByteArray b64urlDecode(const QString &encoded)
{
    QByteArray data = encoded.toLatin1();
    data.replace('-', '+').replace('_', '/');
    while (data.size() % 4 != 0)
        data.append('=');
    return QByteArray::fromBase64(data);
}

QString extractErrorCode(const QJsonObject &body)
{
    for (const char *key : {"error_code", "code"}) {
        const QString code = scalarString(body.value(QLatin1String(key)));
        if (!code.isEmpty())
            return code;
    }
    const QJsonValue err = body.value(QStringLiteral("error"));
    if (err.isString()) {
        const QString code = err.toString();
        if (!code.isEmpty())
            return code;
    } else if (err.isObject()) {
        const QJsonObject o = err.toObject();
        for (const char *key : {"code", "type", "error_code"}) {
            const QString code = scalarString(o.value(QLatin1String(key)));
            if (!code.isEmpty())
                return code;
        }
    }
    return {};
}

bool isPermanentRefreshCode(const QString &code)
{
    const QString c = code.trimmed().toLower();
    return c == QLatin1String("invalid_grant")
           || c == QLatin1String("refresh_token_expired")
           || c == QLatin1String("refresh_token_reused")
           || c == QLatin1String("refresh_token_invalidated")
           || c == QLatin1String("invalid_token")
           || c == QLatin1String("unauthorized")
           || c.startsWith(QLatin1String("refresh_token_"));
}

QString permanentMessage(const QString &code)
{
    const QString c = code.trimmed().toLower();
    if (c == QLatin1String("refresh_token_expired"))
        return QStringLiteral("ChatGPT session expired — sign in again");
    if (c == QLatin1String("refresh_token_reused"))
        return QStringLiteral("ChatGPT session token was already rotated — sign in again");
    if (c == QLatin1String("refresh_token_invalidated"))
        return QStringLiteral("ChatGPT session was revoked — sign in again");
    return QStringLiteral("ChatGPT session is no longer valid — sign in again");
}

} // namespace

QString defaultCodexHome()
{
    const QByteArray env = qgetenv("CODEX_HOME").trimmed();
    if (!env.isEmpty())
        return QDir::cleanPath(QString::fromLocal8Bit(env));
    return QDir::homePath() + QStringLiteral("/.codex");
}

QString defaultAuthFile()
{
    return defaultCodexHome() + QStringLiteral("/auth.json");
}

QString resolveAuthFile(const QString &configuredPath)
{
    QString path = configuredPath.trimmed();
    if (path.isEmpty())
        return defaultAuthFile();
    if (path.startsWith(QLatin1String("~/")))
        path = QDir::homePath() + path.mid(1);
    return QDir::cleanPath(path);
}

QString lockPathForAuthFile(const QString &authFile)
{
    return QFileInfo(authFile).absolutePath() + QStringLiteral("/auth.lock");
}

QString appSessionLockPath()
{
    const QByteArray dataDir = qgetenv("AIUM_DATA_DIR");
    const QString dir = dataDir.isEmpty() ? (QDir::homePath() + QStringLiteral("/.local/share/ai-usage-monitor"))
                                          : QString::fromLocal8Bit(dataDir);
    return dir + QStringLiteral("/codex-auth.lock");
}

QJsonObject decodeJwtClaims(const QString &jwt)
{
    const QStringList parts = jwt.split('.');
    if (parts.size() != 3 || parts.at(1).isEmpty())
        return {};
    const QJsonDocument doc = QJsonDocument::fromJson(b64urlDecode(parts.at(1)));
    return doc.isObject() ? doc.object() : QJsonObject();
}

QDateTime jwtExpiry(const QString &jwt)
{
    const QJsonObject claims = decodeJwtClaims(jwt);
    if (claims.isEmpty())
        return {};
    const QJsonValue exp = claims.value(QStringLiteral("exp"));
    qint64 seconds = 0;
    if (exp.isDouble()) {
        seconds = qint64(exp.toDouble());
    } else if (exp.isString()) {
        bool ok = false;
        seconds = exp.toString().toLongLong(&ok);
        if (!ok)
            return {};
    } else {
        return {};
    }
    if (seconds <= 0)
        return {};
    if (seconds > 100000000000LL)
        seconds /= 1000;
    return QDateTime::fromSecsSinceEpoch(seconds, QTimeZone::UTC);
}

QString accountEmailFromJwt(const QString &jwt)
{
    return emailFromClaims(decodeJwtClaims(jwt));
}

QString accountIdFromJwt(const QString &jwt)
{
    return accountIdFromClaims(decodeJwtClaims(jwt));
}

QString planTypeFromJwt(const QString &jwt)
{
    return planFromClaims(decodeJwtClaims(jwt));
}

bool parseAuthDocument(const QJsonObject &doc, TokenInfo *out, QString *error)
{
    TokenInfo info;
    QJsonObject tokens = doc.value(QStringLiteral("tokens")).toObject();
    // Accept a small JSON token set as well (for forward-compatible app sessions/tests).
    if (tokens.isEmpty()) {
        if (doc.contains(QStringLiteral("access_token")) || doc.contains(QStringLiteral("refresh_token")))
            tokens = doc;
        else if (!doc.isEmpty()) {
            if (error)
                *error = QStringLiteral("session document has no tokens");
            return false;
        }
    }
    info.accessToken = tokens.value(QStringLiteral("access_token")).toString().trimmed();
    info.refreshToken = tokens.value(QStringLiteral("refresh_token")).toString().trimmed();
    info.idToken = tokens.value(QStringLiteral("id_token")).toString().trimmed();
    info.accountId = tokens.value(QStringLiteral("account_id")).toString().trimmed();
    const QString idAccount = accountIdFromJwt(info.idToken);
    if (!idAccount.isEmpty())
        info.accountId = idAccount;
    else {
        const QString accessAccount = accountIdFromJwt(info.accessToken);
        if (!accessAccount.isEmpty())
            info.accountId = accessAccount;
    }
    info.authMode = doc.value(QStringLiteral("auth_mode")).toString().trimmed();
    const QJsonObject provenance = tokens.value(QStringLiteral("oauth_provenance")).toObject();
    info.issuer = provenance.value(QStringLiteral("issuer")).toString().trimmed();
    info.clientId = provenance.value(QStringLiteral("client_id")).toString().trimmed();

    if (!info.refreshToken.isEmpty() && info.accountId.isEmpty()) {
        const QJsonObject refreshClaims = decodeJwtClaims(info.refreshToken);
        Q_UNUSED(refreshClaims);
    }
    const QString idEmail = accountEmailFromJwt(info.idToken);
    const QString accessEmail = accountEmailFromJwt(info.accessToken);
    info.email = !idEmail.isEmpty() ? idEmail : accessEmail;
    const QString idPlan = planTypeFromJwt(info.idToken);
    const QString accessPlan = planTypeFromJwt(info.accessToken);
    info.planType = !idPlan.isEmpty() ? idPlan : accessPlan;
    const QDateTime accessExp = jwtExpiry(info.accessToken);
    const QDateTime idExp = jwtExpiry(info.idToken);
    info.expiresAt = accessExp.isValid() ? accessExp : idExp;

    if (!info.hasAnyToken()) {
        if (error)
            *error = QStringLiteral("session document contains no OAuth tokens");
        return false;
    }
    if (out)
        *out = info;
    return true;
}

bool parseAuthJson(const QByteArray &bytes, TokenInfo *out, QString *error)
{
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseError);
    if (!doc.isObject()) {
        if (error)
            *error = QStringLiteral("invalid JSON session document");
        return false;
    }
    return parseAuthDocument(doc.object(), out, error);
}

bool loadAuthFile(const QString &path, QJsonObject *doc, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("cannot read session file");
        return false;
    }
    QJsonParseError parseError{};
    const QJsonDocument parsed = QJsonDocument::fromJson(f.readAll(), &parseError);
    if (!parsed.isObject()) {
        if (error)
            *error = QStringLiteral("session file is not valid JSON");
        return false;
    }
    if (doc)
        *doc = parsed.object();
    return true;
}

QJsonObject makeAuthDocument(const QString &accessToken, const QString &refreshToken,
                             const QString &idToken, const QDateTime &lastRefresh)
{
    QJsonObject tokens;
    tokens.insert(QStringLiteral("id_token"), idToken);
    tokens.insert(QStringLiteral("access_token"), accessToken);
    tokens.insert(QStringLiteral("refresh_token"), refreshToken);
    const QString accountId = !accountIdFromJwt(idToken).isEmpty() ? accountIdFromJwt(idToken)
                                                                  : accountIdFromJwt(accessToken);
    if (!accountId.isEmpty())
        tokens.insert(QStringLiteral("account_id"), accountId);
    else
        tokens.insert(QStringLiteral("account_id"), QJsonValue::Null);

    QJsonObject provenance{
        {QStringLiteral("issuer"), QString::fromLatin1(kIssuer)},
        {QStringLiteral("client_id"), QString::fromLatin1(kClientId)},
    };
    tokens.insert(QStringLiteral("oauth_provenance"), provenance);

    QJsonObject doc;
    doc.insert(QStringLiteral("auth_mode"), QStringLiteral("chatgpt"));
    doc.insert(QStringLiteral("OPENAI_API_KEY"), QJsonValue::Null);
    doc.insert(QStringLiteral("tokens"), tokens);
    const QDateTime when = lastRefresh.isValid() ? lastRefresh : QDateTime::currentDateTimeUtc();
    doc.insert(QStringLiteral("last_refresh"), when.toUTC().toString(Qt::ISODateWithMs));
    return doc;
}

void setOAuthProvenance(QJsonObject &authDoc, const QString &issuer, const QString &clientId)
{
    QJsonObject tokens = authDoc.value(QStringLiteral("tokens")).toObject();
    QJsonObject provenance{
        {QStringLiteral("issuer"), issuer.isEmpty() ? QString::fromLatin1(kIssuer) : issuer},
        {QStringLiteral("client_id"), clientId.isEmpty() ? QString::fromLatin1(kClientId) : clientId},
    };
    tokens.insert(QStringLiteral("oauth_provenance"), provenance);
    authDoc.insert(QStringLiteral("tokens"), tokens);
}

bool applyTokenResponse(QJsonObject &authDoc, const QJsonObject &response, const QDateTime &now,
                        TokenInfo *out, QString *error)
{
    const QString newAccess = response.value(QStringLiteral("access_token")).toString().trimmed();
    const QString newRefresh = response.value(QStringLiteral("refresh_token")).toString().trimmed();
    const QString newId = response.value(QStringLiteral("id_token")).toString().trimmed();

    QJsonObject tokens = authDoc.value(QStringLiteral("tokens")).toObject();
    if (tokens.isEmpty() && (authDoc.contains(QStringLiteral("access_token")))) {
        // Migrate a small flat token set into the Codex CLI shape.
        tokens = authDoc;
        authDoc = QJsonObject{};
    }
    if (newAccess.isEmpty() && response.contains(QStringLiteral("access_token")) == false
        && tokens.value(QStringLiteral("access_token")).toString().isEmpty()) {
        if (error)
            *error = QStringLiteral("token response contained no access token");
        return false;
    }
    if (!newAccess.isEmpty())
        tokens.insert(QStringLiteral("access_token"), newAccess);
    if (!newRefresh.isEmpty())
        tokens.insert(QStringLiteral("refresh_token"), newRefresh);
    if (!newId.isEmpty())
        tokens.insert(QStringLiteral("id_token"), newId);

    const QString idToken = tokens.value(QStringLiteral("id_token")).toString();
    const QString accessToken = tokens.value(QStringLiteral("access_token")).toString();
    QString accountId = tokens.value(QStringLiteral("account_id")).toString();
    if (!idToken.isEmpty()) {
        const QString fromId = accountIdFromJwt(idToken);
        if (!fromId.isEmpty())
            accountId = fromId;
    }
    if (accountId.isEmpty()) {
        const QString fromAccess = accountIdFromJwt(accessToken);
        if (!fromAccess.isEmpty())
            accountId = fromAccess;
    }
    if (!accountId.isEmpty())
        tokens.insert(QStringLiteral("account_id"), accountId);

    if (tokens.value(QStringLiteral("id_token")).isUndefined())
        tokens.insert(QStringLiteral("id_token"), QString());
    if (tokens.value(QStringLiteral("refresh_token")).isUndefined())
        tokens.insert(QStringLiteral("refresh_token"), QString());

    authDoc.insert(QStringLiteral("tokens"), tokens);
    if (!authDoc.contains(QStringLiteral("auth_mode")) || authDoc.value(QStringLiteral("auth_mode")).toString().isEmpty())
        authDoc.insert(QStringLiteral("auth_mode"), QStringLiteral("chatgpt"));
    authDoc.insert(QStringLiteral("last_refresh"), now.toUTC().toString(Qt::ISODateWithMs));

    TokenInfo info;
    if (!parseAuthDocument(authDoc, &info, error))
        return false;
    if (out)
        *out = info;
    return true;
}

bool shouldRefresh(const TokenInfo &info, const QDateTime &now, int windowMinutes)
{
    if (info.refreshToken.isEmpty())
        return false;
    if (info.accessToken.isEmpty())
        return true;
    if (!info.expiresAt.isValid())
        return false; // opaque token: rely on 401/403 response instead of guessing expiry
    return info.expiresAt <= now.addSecs(qint64(windowMinutes) * 60);
}

QString planDisplayName(const QString &rawPlan)
{
    const QString p = rawPlan.trimmed();
    if (p.isEmpty())
        return {};
    const QString lower = p.toLower();
    if (lower == QLatin1String("plus"))
        return QStringLiteral("Plus");
    if (lower == QLatin1String("pro"))
        return QStringLiteral("Pro");
    if (lower == QLatin1String("free"))
        return QStringLiteral("Free");
    if (lower == QLatin1String("business"))
        return QStringLiteral("Business");
    if (lower == QLatin1String("enterprise"))
        return QStringLiteral("Enterprise");
    if (lower == QLatin1String("edu"))
        return QStringLiteral("Edu");
    return p.left(1).toUpper() + p.mid(1);
}

QUrl authorizeUrl(const QString &redirectUri, const QString &state, const QString &codeChallenge,
                  bool selectAccount)
{
    QUrl url(QStringLiteral("%1/oauth/authorize").arg(QString::fromLatin1(kIssuer)));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("response_type"), QStringLiteral("code"));
    q.addQueryItem(QStringLiteral("client_id"), QString::fromLatin1(kClientId));
    q.addQueryItem(QStringLiteral("redirect_uri"), redirectUri);
    q.addQueryItem(QStringLiteral("scope"), QString::fromLatin1(kScopes));
    q.addQueryItem(QStringLiteral("code_challenge"), codeChallenge);
    q.addQueryItem(QStringLiteral("code_challenge_method"), QStringLiteral("S256"));
    q.addQueryItem(QStringLiteral("state"), state);
    q.addQueryItem(QStringLiteral("id_token_add_organizations"), QStringLiteral("true"));
    q.addQueryItem(QStringLiteral("codex_cli_simplified_flow"), QStringLiteral("true"));
    q.addQueryItem(QStringLiteral("originator"), QString::fromLatin1(kOriginator));
    if (selectAccount)
        q.addQueryItem(QStringLiteral("prompt"), QStringLiteral("select_account"));
    url.setQuery(q);
    return url;
}

QByteArray codeExchangeForm(const QString &code, const QString &redirectUri,
                            const QString &codeVerifier, const QString &clientId)
{
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("authorization_code"));
    q.addQueryItem(QStringLiteral("code"), code);
    q.addQueryItem(QStringLiteral("redirect_uri"), redirectUri);
    q.addQueryItem(QStringLiteral("client_id"), clientId.isEmpty() ? QString::fromLatin1(kClientId) : clientId);
    q.addQueryItem(QStringLiteral("code_verifier"), codeVerifier);
    return q.toString(QUrl::FullyEncoded).toLatin1();
}

RefreshError classifyRefreshFailure(int status, const QJsonObject &body, const QString &transportError)
{
    RefreshError out;
    const QString code = extractErrorCode(body);
    out.code = code;
    if (!transportError.isEmpty() || status == 0) {
        out.kind = RefreshClassification::TransientFailure;
        out.message = transportError.isEmpty()
                          ? QStringLiteral("Could not reach OpenAI sign-in service")
                          : QStringLiteral("Could not reach OpenAI sign-in service: ") + transportError;
        return out;
    }
    if (status == 401) {
        out.kind = RefreshClassification::PermanentAuthFailure;
        out.message = code.isEmpty() ? QStringLiteral("ChatGPT session expired — sign in again")
                                     : permanentMessage(code);
        return out;
    }
    if (status == 400 && isPermanentRefreshCode(code)) {
        out.kind = RefreshClassification::PermanentAuthFailure;
        out.message = permanentMessage(code);
        return out;
    }
    if (status == 400 && code.compare(QLatin1String("invalid_request"), Qt::CaseInsensitive) == 0) {
        // A malformed/unsupported request is not proof that the user's session expired.
        out.kind = RefreshClassification::TransientFailure;
        out.message = QStringLiteral("OpenAI sign-in service could not refresh the session");
        return out;
    }
    out.kind = RefreshClassification::TransientFailure;
    if (status == 429)
        out.message = QStringLiteral("OpenAI sign-in service is rate-limited (HTTP 429); retry later");
    else if (status == 403)
        out.message = QStringLiteral("OpenAI sign-in service refused the refresh request (HTTP 403)");
    else if (status >= 500)
        out.message = QStringLiteral("OpenAI sign-in service is temporarily unavailable (HTTP %1)").arg(status);
    else
        out.message = QStringLiteral("Could not refresh ChatGPT session (HTTP %1)").arg(status);
    return out;
}

bool writeJsonFileAtomic(const QString &path, const QJsonObject &doc, QString *error)
{
    const QFileInfo fi(path);
    QDir dir(fi.absolutePath());
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        if (error)
            *error = QStringLiteral("cannot create directory for credentials");
        return false;
    }
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    // QSaveFile writes a private temporary file in the same directory and renames atomically.
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    const QByteArray data = QJsonDocument(doc).toJson(QJsonDocument::Indented);
    if (f.write(data) != data.size()) {
        if (error)
            *error = f.errorString();
        f.cancelWriting();
        return false;
    }
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
#ifdef Q_OS_UNIX
    const QByteArray encoded = QFile::encodeName(path);
    ::chmod(encoded.constData(), S_IRUSR | S_IWUSR);
    const int fd = ::open(encoded.constData(), O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        ::fsync(fd);
        ::close(fd);
    }
    const QByteArray dirEncoded = QFile::encodeName(fi.absolutePath());
    const int dfd = ::open(dirEncoded.constData(), O_RDONLY | O_CLOEXEC | O_DIRECTORY);
    if (dfd >= 0) {
        ::fsync(dfd);
        ::close(dfd);
    }
#else
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
#endif
    return true;
}

bool writeAuthFileAtomic(const QString &path, const QJsonObject &doc, QString *error)
{
    return writeJsonFileAtomic(path, doc, error);
}

ProcessLock::ProcessLock(const QString &path) : m_path(path)
{
}

ProcessLock::~ProcessLock()
{
    unlock();
}

bool ProcessLock::tryLock()
{
    if (m_locked)
        return true;
    QFileInfo fi(m_path);
    if (!QDir().mkpath(fi.absolutePath()))
        return false;
#ifdef Q_OS_UNIX
    const QByteArray encoded = QFile::encodeName(m_path);
    const int fd = ::open(encoded.constData(), O_RDWR | O_CREAT | O_CLOEXEC, S_IRUSR | S_IWUSR);
    if (fd < 0)
        return false;
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        ::close(fd);
        return false;
    }
    m_fd = fd;
    m_locked = true;
    return true;
#else
    m_locked = false;
    return true;
#endif
}

void ProcessLock::unlock()
{
    if (!m_locked)
        return;
#ifdef Q_OS_UNIX
    if (m_fd >= 0) {
        ::flock(m_fd, LOCK_UN);
        ::close(m_fd);
        m_fd = -1;
    }
#endif
    m_locked = false;
}

} // namespace aium::CodexAuth
