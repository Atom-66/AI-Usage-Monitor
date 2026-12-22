#pragma once

#include "core/provider.h"
#include "core/httpclient.h"

#include <QProcess>

namespace aium {

class OpenCodeGoProvider : public Provider {
    Q_OBJECT
public:
    using Provider::Provider;
    QString type() const override { return "opencode-go"; }
    QString displayName() const override { return "OpenCode Go"; }
    QString defaultIcon() const override { return "opencode"; }
    Capability declaredCapabilities() const override;
    void fetch(Done done) override;

    static bool parseUsage(const QJsonDocument &doc, QVector<LimitInfo> &limits, QString &error);
    QString resolveSecret() const override;
    QString secretSourceDescription() const override;
    QString existingSecret(QString *source = nullptr) const override;

private:
    void fetchUsage(const QString &token, bool triedFallback, ProviderSnapshot snap, Done done);
    void finishWithLocal(ProviderSnapshot snap, Done done);
    void readLocalStats(ProviderSnapshot &snap) const;
    HttpClient m_http;
};

class OpenRouterProvider : public Provider {
    Q_OBJECT
public:
    using Provider::Provider;
    QString type() const override { return "openrouter"; }
    QString displayName() const override { return "OpenRouter"; }
    QString defaultIcon() const override { return "openrouter"; }
    Capability declaredCapabilities() const override;
    void fetch(Done done) override;

    static void parseCredits(const QJsonDocument &doc, ProviderSnapshot &snap, QString &error);
    static void parseKey(const QJsonDocument &doc, ProviderSnapshot &snap, QString &error);

private:
    HttpClient m_http;
};

class AntigravityProvider : public Provider {
    Q_OBJECT
public:
    using Provider::Provider;
    ~AntigravityProvider() override;
    QString type() const override { return "antigravity"; }
    QString displayName() const override { return "Google Antigravity"; }
    QString defaultIcon() const override { return "antigravity"; }
    Capability declaredCapabilities() const override;
    void fetch(Done done) override;

    static bool parseUsage(const QByteArray &output, ProviderSnapshot &snap, QString &error,
                           const QString &planName = QStringLiteral("Google Antigravity"));
};

class HermesProvider : public Provider {
    Q_OBJECT
public:
    using Provider::Provider;
    QString type() const override { return "hermes"; }
    QString displayName() const override { return "Hermes Agent"; }
    QString defaultIcon() const override { return "hermes"; }
    Capability declaredCapabilities() const override;
    void fetch(Done done) override;

    bool readLocalStats(const QString &dbPath, ProviderSnapshot &snap, QString &error) const;
    static void parseRemoteAnalytics(const QJsonObject &root, ProviderSnapshot &snap);
    static void applyRemoteStatus(const QJsonObject &status, ProviderSnapshot &snap);

private:
    void fetchRemote(const QString &baseUrl, const QString &token, ProviderSnapshot snap, Done done);
    void requestRemote(const QString &base, const QString &accessToken, const QJsonObject &tokenSet,
                       bool jsonToken, bool retried, ProviderSnapshot snap, Done done);
    void refreshRemote(const QString &base, const QJsonObject &tokenSet, ProviderSnapshot snap, Done done);
    void saveTokenSet(const QJsonObject &tokenSet);
    HttpClient m_http;
};

class CopilotProvider : public Provider {
    Q_OBJECT
public:
    using Provider::Provider;
    QString type() const override { return "github-copilot"; }
    QString displayName() const override { return "GitHub Copilot"; }
    QString defaultIcon() const override { return "copilot"; }
    Capability declaredCapabilities() const override;
    void fetch(Done done) override;

    static void parseAiCreditUsage(const QJsonDocument &doc, ProviderSnapshot &snap);
    static void parsePremiumUsage(const QJsonDocument &doc, ProviderSnapshot &snap);

private:
    HttpClient m_http;
};

class CodexProvider : public Provider {
    Q_OBJECT
public:
    using Provider::Provider;
    QString type() const override { return "codex"; }
    QString displayName() const override { return "ChatGPT / Codex"; }
    QString defaultIcon() const override { return "codex"; }
    Capability declaredCapabilities() const override;
    void fetch(Done done) override;

    static void parseUsagePayload(const QJsonDocument &doc, ProviderSnapshot &snap);

private:
    HttpClient m_http;
};

class ClaudeCodeProvider : public Provider {
    Q_OBJECT
public:
    using Provider::Provider;
    QString type() const override { return "claude-code"; }
    QString displayName() const override { return "Claude / Claude Code"; }
    QString defaultIcon() const override { return "claude"; }
    Capability declaredCapabilities() const override;
    void fetch(Done done) override;

    static void parseUsagePayload(const QJsonDocument &doc, ProviderSnapshot &snap);

private:
    HttpClient m_http;
};

class DeepSeekProvider : public Provider {
    Q_OBJECT
public:
    using Provider::Provider;
    QString type() const override { return "deepseek"; }
    QString displayName() const override { return "DeepSeek API"; }
    QString defaultIcon() const override { return "deepseek"; }
    Capability declaredCapabilities() const override;
    void fetch(Done done) override;

    static bool parseBalance(const QJsonDocument &doc, ProviderSnapshot &snap, QString &error);

private:
    HttpClient m_http;
};

class OpenAIProvider : public Provider {
    Q_OBJECT
public:
    using Provider::Provider;
    QString type() const override { return "openai"; }
    QString displayName() const override { return "OpenAI API"; }
    QString defaultIcon() const override { return "openai"; }
    Capability declaredCapabilities() const override;
    void fetch(Done done) override;

    static bool parseCosts(const QJsonDocument &doc, ProviderSnapshot &snap, QString &error);

private:
    HttpClient m_http;
};

class AnthropicProvider : public Provider {
    Q_OBJECT
public:
    using Provider::Provider;
    QString type() const override { return "anthropic"; }
    QString displayName() const override { return "Anthropic API"; }
    QString defaultIcon() const override { return "anthropic"; }
    Capability declaredCapabilities() const override;
    void fetch(Done done) override;

    static bool parseCosts(const QJsonDocument &doc, ProviderSnapshot &snap, QString &error);

private:
    HttpClient m_http;
};

class GeminiProvider : public Provider {
    Q_OBJECT
public:
    using Provider::Provider;
    QString type() const override { return "gemini"; }
    QString displayName() const override { return "Google AI Pro / Gemini API"; }
    QString defaultIcon() const override { return "gemini"; }
    Capability declaredCapabilities() const override;
    void fetch(Done done) override;
};

} // namespace aium
