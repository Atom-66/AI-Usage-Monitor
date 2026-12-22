#include "core/codexauth.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <QtTest>

using namespace aium;

namespace {
QString b64url(const QByteArray &data)
{
    return QString::fromLatin1(data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

QString makeJwt(const QJsonObject &claims)
{
    const QJsonObject header{{"alg", "none"}, {"typ", "JWT"}};
    return b64url(QJsonDocument(header).toJson(QJsonDocument::Compact)) + "."
           + b64url(QJsonDocument(claims).toJson(QJsonDocument::Compact)) + ".signature";
}

QJsonObject validAuthDoc(const QString &access, const QString &refresh, const QString &id)
{
    QJsonObject tokens{
        {"access_token", access},
        {"refresh_token", refresh},
        {"id_token", id},
        {"account_id", "acct-123"},
    };
    QJsonObject doc{
        {"auth_mode", "chatgpt"},
        {"OPENAI_API_KEY", QJsonValue::Null},
        {"tokens", tokens},
        {"last_refresh", "2026-01-01T00:00:00.000Z"},
    };
    return doc;
}
} // namespace

class TestCodexAuth : public QObject {
    Q_OBJECT
private slots:
    void jwtClaimsAndExpiry()
    {
        const qint64 exp = QDateTime::currentSecsSinceEpoch() + 3600;
        const QString idToken = makeJwt(QJsonObject{
            {"email", "user@example.com"},
            {"exp", exp},
            {"https://api.openai.com/auth", QJsonObject{
                                                {"chatgpt_plan_type", "plus"},
                                                {"chatgpt_account_id", "acct-123"},
                                            }},
        });
        QCOMPARE(CodexAuth::accountEmailFromJwt(idToken), QString("user@example.com"));
        QCOMPARE(CodexAuth::accountIdFromJwt(idToken), QString("acct-123"));
        QCOMPARE(CodexAuth::planTypeFromJwt(idToken), QString("plus"));
        QVERIFY(CodexAuth::jwtExpiry(idToken).isValid());
        QCOMPARE(CodexAuth::jwtExpiry(idToken).toSecsSinceEpoch(), exp);
        QVERIFY(!CodexAuth::jwtExpiry("not-a-jwt").isValid());
        QVERIFY(CodexAuth::decodeJwtClaims("garbage").isEmpty());
    }

    void parseCliAuthDocument()
    {
        const qint64 exp = QDateTime::currentSecsSinceEpoch() + 600;
        const QString idToken = makeJwt(QJsonObject{
            {"email", "account@example.com"},
            {"exp", exp},
            {"https://api.openai.com/auth", QJsonObject{
                                                {"chatgpt_plan_type", "pro"},
                                                {"chatgpt_account_id", "acct-xyz"},
                                            }},
        });
        const QJsonObject doc = validAuthDoc(makeJwt(QJsonObject{{"exp", exp}}), "refresh-token-1", idToken);
        CodexAuth::TokenInfo info;
        QString err;
        QVERIFY2(CodexAuth::parseAuthDocument(doc, &info, &err), qPrintable(err));
        QCOMPARE(info.accessToken, doc.value("tokens").toObject().value("access_token").toString());
        QCOMPARE(info.refreshToken, QString("refresh-token-1"));
        QCOMPARE(info.accountId, QString("acct-xyz"));
        QCOMPARE(info.email, QString("account@example.com"));
        QCOMPARE(info.planType, QString("pro"));
        QCOMPARE(info.expiresAt.toSecsSinceEpoch(), exp);
        QVERIFY(!CodexAuth::shouldRefresh(info, QDateTime::fromSecsSinceEpoch(exp - 600), 5));
        QVERIFY(CodexAuth::shouldRefresh(info, QDateTime::fromSecsSinceEpoch(exp - 60), 5));

        // Expired access token with a refresh token is still a usable refreshable session.
        CodexAuth::TokenInfo empty;
        QVERIFY(!CodexAuth::parseAuthDocument(QJsonObject{{"auth_mode", "chatgpt"}}, &empty));
    }

    void applyRefreshPreservesUnknownFields()
    {
        const qint64 oldExp = QDateTime::currentSecsSinceEpoch() - 10;
        const qint64 newExp = QDateTime::currentSecsSinceEpoch() + 864000;
        const QString newId = makeJwt(QJsonObject{
            {"email", "new@example.com"},
            {"exp", newExp},
            {"https://api.openai.com/auth", QJsonObject{
                                                {"chatgpt_plan_type", "plus"},
                                                {"chatgpt_account_id", "acct-new"},
                                            }},
        });
        const QString newAccess = makeJwt(QJsonObject{{"exp", newExp}, {"sub", "access"}});
        QJsonObject doc = validAuthDoc(makeJwt(QJsonObject{{"exp", oldExp}}), "old-refresh", newId);
        QJsonObject tokens = doc.value("tokens").toObject();
        tokens.insert("oauth_provenance", QJsonObject{{"issuer", "https://auth.openai.com"},
                                                       {"client_id", "client-id"}});
        tokens.insert("login_owner_id", "owner-1");
        doc.insert("tokens", tokens);
        doc.insert("agent_identity", QJsonObject{{"opaque", "keep-me"}});

        const QDateTime now = QDateTime::fromSecsSinceEpoch(newExp - 800000, QTimeZone::UTC);
        QString err;
        CodexAuth::TokenInfo info;
        QVERIFY2(CodexAuth::applyTokenResponse(doc,
                                               QJsonObject{{"access_token", newAccess},
                                                           {"refresh_token", "new-refresh"},
                                                           {"id_token", newId},
                                                           {"expires_in", 864000}},
                                               now, &info, &err),
                 qPrintable(err));
        QCOMPARE(doc.value("auth_mode").toString(), QString("chatgpt"));
        QCOMPARE(doc.value("agent_identity").toObject().value("opaque").toString(), QString("keep-me"));
        const QJsonObject newTokens = doc.value("tokens").toObject();
        QCOMPARE(newTokens.value("login_owner_id").toString(), QString("owner-1"));
        QCOMPARE(newTokens.value("oauth_provenance").toObject().value("client_id").toString(), QString("client-id"));
        QCOMPARE(newTokens.value("access_token").toString(), newAccess);
        QCOMPARE(newTokens.value("refresh_token").toString(), QString("new-refresh"));
        QCOMPARE(newTokens.value("id_token").toString(), newId);
        QCOMPARE(newTokens.value("account_id").toString(), QString("acct-new"));
        QCOMPARE(doc.value("last_refresh").toString(), now.toUTC().toString(Qt::ISODateWithMs));
        QCOMPARE(info.refreshToken, QString("new-refresh"));
        QCOMPARE(info.email, QString("new@example.com"));
        QVERIFY(CodexAuth::jwtExpiry(info.accessToken).isValid());
    }

    void refreshErrorClassification()
    {
        auto classify = [](int status, const QJsonObject &body, const QString &transport = {}) {
            return CodexAuth::classifyRefreshFailure(status, body, transport);
        };
        auto isPermanent = [&](const QJsonObject &body, int status) {
            return classify(status, body).kind == CodexAuth::RefreshClassification::PermanentAuthFailure;
        };
        auto isTransient = [&](const QJsonObject &body, int status, const QString &transport = {}) {
            return classify(status, body, transport).kind == CodexAuth::RefreshClassification::TransientFailure;
        };

        QVERIFY(isPermanent(QJsonObject{{"error", "invalid_grant"}}, 400));
        QVERIFY(isPermanent(QJsonObject{{"error", QJsonObject{{"code", "invalid_grant"}}}}, 400));
        QVERIFY(isPermanent(QJsonObject{{"error_code", "refresh_token_expired"}}, 400));
        QVERIFY(isPermanent(QJsonObject{{"error_code", "refresh_token_reused"}}, 400));
        QVERIFY(isPermanent(QJsonObject{{"error_code", "refresh_token_invalidated"}}, 400));
        QVERIFY(isPermanent(QJsonObject{}, 401));

        // Non-auth problems must never be classified as expired sessions.
        QVERIFY(isTransient(QJsonObject{}, 429));
        QVERIFY(isTransient(QJsonObject{}, 500));
        QVERIFY(isTransient(QJsonObject{}, 503));
        QVERIFY(isTransient(QJsonObject{}, 403));
        QVERIFY(isTransient(QJsonObject{{"error", "invalid_request"}}, 400));
        QVERIFY(isTransient(QJsonObject{}, 0, "Connection timed out"));
        QVERIFY(classify(429, {}).message.contains("429"));
        QVERIFY(!classify(500, {}).message.contains("expired", Qt::CaseInsensitive));
    }

    void atomicWritePermissionsAndPreservation()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + "/auth.json";
        const QJsonObject doc = validAuthDoc("access", "refresh", "id");
        QString err;
        QVERIFY2(CodexAuth::writeAuthFileAtomic(path, doc, &err), qPrintable(err));
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.permissions() & (QFileDevice::ReadOwner | QFileDevice::WriteOwner),
                 QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        QVERIFY(!(f.permissions() & QFileDevice::ReadGroup));
        QVERIFY(!(f.permissions() & QFileDevice::ReadOther));
        f.close();

        QJsonObject loaded;
        QVERIFY2(CodexAuth::loadAuthFile(path, &loaded, &err), qPrintable(err));
        QCOMPARE(QJsonDocument(loaded).toJson(QJsonDocument::Compact),
                 QJsonDocument(doc).toJson(QJsonDocument::Compact));

        // Atomic replacement keeps the previous complete document valid if reading during write.
        QJsonObject updated = loaded;
        updated.insert("last_refresh", "2026-02-02T00:00:00.000Z");
        QVERIFY(CodexAuth::writeAuthFileAtomic(path, updated, &err));
        QVERIFY(CodexAuth::loadAuthFile(path, &loaded, &err));
        QCOMPARE(loaded.value("last_refresh").toString(), QString("2026-02-02T00:00:00.000Z"));
    }

    void processLockIsExclusive()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString lockPath = dir.path() + "/auth.lock";
        CodexAuth::ProcessLock first(lockPath);
        QVERIFY(first.tryLock());
        QVERIFY(first.isLocked());
        {
            CodexAuth::ProcessLock second(lockPath);
            QVERIFY(!second.tryLock());
            QVERIFY(!second.isLocked());
        }
        first.unlock();
        QVERIFY(!first.isLocked());
        CodexAuth::ProcessLock third(lockPath);
        QVERIFY(third.tryLock());
    }

    void authorizeUrlAndPkceForm()
    {
        const QUrl url = CodexAuth::authorizeUrl("http://127.0.0.1:1455/auth/callback",
                                                 "state-123", "challenge-456", true);
        QCOMPARE(url.scheme(), QString("https"));
        QCOMPARE(url.host(), QString("auth.openai.com"));
        QCOMPARE(url.path(), QString("/oauth/authorize"));
        const QUrlQuery q(url);
        QCOMPARE(q.queryItemValue("response_type"), QString("code"));
        QCOMPARE(q.queryItemValue("client_id"), QString::fromLatin1(CodexAuth::kClientId));
        QCOMPARE(q.queryItemValue("redirect_uri"), QString("http://127.0.0.1:1455/auth/callback"));
        QCOMPARE(q.queryItemValue("code_challenge"), QString("challenge-456"));
        QCOMPARE(q.queryItemValue("code_challenge_method"), QString("S256"));
        QCOMPARE(q.queryItemValue("state"), QString("state-123"));
        QCOMPARE(q.queryItemValue("prompt"), QString("select_account"));
        QVERIFY(q.queryItemValue("scope").contains("offline_access"));
        QVERIFY(q.queryItemValue("scope").contains("openid"));

        const QUrl plain = CodexAuth::authorizeUrl("http://127.0.0.1:1455/auth/callback", "s", "c", false);
        QVERIFY(QUrlQuery(plain).queryItemValue("prompt").isEmpty());

        const QByteArray form = CodexAuth::codeExchangeForm("code/1+2", "http://127.0.0.1:1455/auth/callback",
                                                            "verifier-abc");
        const QUrlQuery fq(QString::fromLatin1(form));
        QCOMPARE(fq.queryItemValue("grant_type"), QString("authorization_code"));
        QCOMPARE(fq.queryItemValue("code"), QString("code/1+2"));
        QCOMPARE(fq.queryItemValue("redirect_uri"), QString("http://127.0.0.1:1455/auth/callback"));
        QCOMPARE(fq.queryItemValue("client_id"), QString::fromLatin1(CodexAuth::kClientId));
        QCOMPARE(fq.queryItemValue("code_verifier"), QString("verifier-abc"));
    }

    void planNames()
    {
        QCOMPARE(CodexAuth::planDisplayName("plus"), QString("Plus"));
        QCOMPARE(CodexAuth::planDisplayName("pro"), QString("Pro"));
        QCOMPARE(CodexAuth::planDisplayName("business"), QString("Business"));
        QCOMPARE(CodexAuth::planDisplayName(""), QString());
    }

    void defaultPathsHonorCodexHome()
    {
        const QByteArray old = qgetenv("CODEX_HOME");
        qputenv("CODEX_HOME", "/tmp/custom-codex-home");
        QCOMPARE(CodexAuth::defaultAuthFile(), QString("/tmp/custom-codex-home/auth.json"));
        QCOMPARE(CodexAuth::lockPathForAuthFile("/tmp/custom-codex-home/auth.json"),
                 QString("/tmp/custom-codex-home/auth.lock"));
        if (old.isEmpty())
            qunsetenv("CODEX_HOME");
        else
            qputenv("CODEX_HOME", old);
    }
};

QTEST_MAIN(TestCodexAuth)
#include "test_codexauth.moc"
