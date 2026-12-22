#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QString>
#include <QUrl>

namespace aium::CodexAuth {

// Official Codex CLI OAuth client and endpoints. The client id is a public PKCE client.
inline constexpr const char *kClientId = "app_EMoamEEZ73f0CkXaXp7hrann";
inline constexpr const char *kIssuer = "https://auth.openai.com";
inline constexpr const char *kTokenUrl = "https://auth.openai.com/oauth/token";
inline constexpr const char *kScopes =
    "openid profile email offline_access api.connectors.read api.connectors.invoke";
inline constexpr const char *kUsageUrl = "https://chatgpt.com/backend-api/wham/usage";
inline constexpr const char *kOriginator = "codex_cli_rs";

struct TokenInfo {
    QString accessToken;
    QString refreshToken;
    QString idToken;
    QString accountId;
    QString email;
    QString planType;
    QString authMode;
    QString issuer;
    QString clientId;
    QDateTime expiresAt;

    bool hasAnyToken() const { return !accessToken.isEmpty() || !refreshToken.isEmpty(); }
};

enum class RefreshClassification {
    Success,
    PermanentAuthFailure,
    TransientFailure,
};

struct RefreshError {
    RefreshClassification kind = RefreshClassification::TransientFailure;
    QString code;
    QString message;
};

QString defaultCodexHome();
QString defaultAuthFile();
QString resolveAuthFile(const QString &configuredPath = {});
QString lockPathForAuthFile(const QString &authFile);
QString appSessionLockPath();

// JWT helpers accept the raw JWT string and never return credentials except by parsing claims.
QJsonObject decodeJwtClaims(const QString &jwt);
QDateTime jwtExpiry(const QString &jwt);
QString accountEmailFromJwt(const QString &jwt);
QString accountIdFromJwt(const QString &jwt);
QString planTypeFromJwt(const QString &jwt);

// Parses an AuthDotJson document ($CODEX_HOME/auth.json shape) or a JSON token set.
bool parseAuthDocument(const QJsonObject &doc, TokenInfo *out, QString *error = nullptr);
bool parseAuthJson(const QByteArray &bytes, TokenInfo *out, QString *error = nullptr);
bool loadAuthFile(const QString &path, QJsonObject *doc, QString *error = nullptr);

// Builds a document compatible with current Codex CLI (`auth_mode`, tokens, last_refresh).
QJsonObject makeAuthDocument(const QString &accessToken, const QString &refreshToken,
                             const QString &idToken, const QDateTime &lastRefresh = {});
void setOAuthProvenance(QJsonObject &authDoc, const QString &issuer = QString::fromLatin1(kIssuer),
                        const QString &clientId = QString::fromLatin1(kClientId));

// Applies a token response while preserving unknown/forward-compatible fields.
bool applyTokenResponse(QJsonObject &authDoc, const QJsonObject &response, const QDateTime &now,
                        TokenInfo *out = nullptr, QString *error = nullptr);

// Proactive expiry check: true when the access token is missing/expired or within windowMinutes.
bool shouldRefresh(const TokenInfo &info, const QDateTime &now = QDateTime::currentDateTimeUtc(),
                   int windowMinutes = 5);

QString planDisplayName(const QString &rawPlan);

// OAuth PKCE helpers used by the in-app browser login flow.
QUrl authorizeUrl(const QString &redirectUri, const QString &state, const QString &codeChallenge,
                  bool selectAccount = false);
QByteArray codeExchangeForm(const QString &code, const QString &redirectUri,
                            const QString &codeVerifier,
                            const QString &clientId = QString::fromLatin1(kClientId));

RefreshError classifyRefreshFailure(int status, const QJsonObject &body,
                                    const QString &transportError = {});

// Atomic JSON write: complete file replacement, private 0600 permissions, fsync.
bool writeJsonFileAtomic(const QString &path, const QJsonObject &doc, QString *error = nullptr);
bool writeAuthFileAtomic(const QString &path, const QJsonObject &doc, QString *error = nullptr);

// Advisory cross-process lock (flock) shared with the official Codex CLI (`auth.lock`).
class ProcessLock {
public:
    explicit ProcessLock(const QString &path);
    ~ProcessLock();

    ProcessLock(const ProcessLock &) = delete;
    ProcessLock &operator=(const ProcessLock &) = delete;

    bool tryLock();
    void unlock();
    bool isLocked() const { return m_locked; }
    QString path() const { return m_path; }

private:
    QString m_path;
    int m_fd = -1;
    bool m_locked = false;
};

} // namespace aium::CodexAuth
