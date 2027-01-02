#include "core/monitor.h"
#include "core/codexauth.h"
#include "core/detection.h"
#include "core/i18n.h"
#include "core/provider.h"
#include "providers/providers.h"
#include "providers/helpers.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QSet>
#include <QDebug>
#include <algorithm>
#include <cmath>

namespace aium {

namespace {
bool configuredFor(const ProviderSnapshot &s, const ProviderConfig &cfg, bool hasSecret)
{
    const QJsonObject ms = cfg.manualSubscription;
    const bool manual = ms.value("enabled").toBool(!ms.value("name").toString().isEmpty())
                        && !ms.value("name").toString().isEmpty();
    if (manual)
        return true;
    if (cfg.type == QLatin1String("hermes")
        && !cfg.options.value("baseUrl").toString().trimmed().isEmpty())
        return true;
    if (s.authStatus == QLatin1String("authorized") || s.authStatus == QLatin1String("unauthorized")
        || s.authStatus == QLatin1String("expired"))
        return true;
    if (s.connection == QLatin1String("online") || s.connection == QLatin1String("degraded"))
        return true;
    if (s.confidence == QLatin1String("local") && s.connection != QLatin1String("not_configured"))
        return true;
    return hasSecret;
}

ProviderConfig defaultConfig(const QString &type, const QString &name, const QString &icon,
                             const QString &envVar, const QString &secretKey, bool enabled)
{
    ProviderConfig c;
    c.type = type;
    c.id = type;
    c.name = name;
    c.icon = icon;
    c.envVar = envVar;
    c.secretKey = secretKey;
    c.enabled = enabled;
    return c;
}
} // namespace

Monitor::Monitor(QObject *parent)
    : QObject(parent), m_engine(&m_history), m_timer(this)
{
    m_timer.setInterval(5000);
    connect(&m_timer, &QTimer::timeout, this, &Monitor::tick);
}

Monitor::~Monitor()
{
    for (auto *p : m_providers)
        delete p;
    m_providers.clear();
}

int Monitor::effectiveInterval(const ProviderConfig &cfg) const
{
    if (cfg.refreshSeconds > 0)
        return qMax(30, int(cfg.refreshSeconds));
    return qMax(30, m_settings.refreshSeconds);
}

qint64 Monitor::backoffSeconds(int intervalSeconds, int failures)
{
    const int n = qMax(1, failures);
    const qint64 raw = qint64(qMax(30, intervalSeconds)) * (1LL << qMin(n - 1, 6));
    return qBound<qint64>(qint64(30), raw, qint64(1800));
}

qint64 Monitor::nowSecs() const
{
    return m_nowFn ? m_nowFn() : QDateTime::currentSecsSinceEpoch();
}

void Monitor::setupDefaultProviders()
{
    m_settings.providers.clear();
    // Enabled out of the box: integrations that work with local sessions or documented env keys.
    m_settings.providers.append(defaultConfig("opencode-go", "OpenCode Go", "opencode", "OPENCODE_GO_API_KEY", "opencode-go-api-key", true));
    m_settings.providers.append(defaultConfig("openrouter", "OpenRouter", "openrouter", "OPENROUTER_API_KEY", "openrouter-api-key", true));
    m_settings.providers.append(defaultConfig("antigravity", "Google Antigravity", "antigravity", "", "", true));
    m_settings.providers.append(defaultConfig("hermes", "Hermes Agent", "hermes", "", "", true));
    m_settings.providers.append(defaultConfig("github-copilot", "GitHub Copilot", "copilot", "GH_TOKEN", "github-token", true));
    // Disabled until the user authorizes them or enables the integration.
    m_settings.providers.append(defaultConfig("codex", "ChatGPT / Codex", "codex", "", "codex-token", false));
    m_settings.providers.append(defaultConfig("claude-code", "Claude / Claude Code", "claude", "", "claude-token", false));
    m_settings.providers.append(defaultConfig("deepseek", "DeepSeek API", "deepseek", "DEEPSEEK_API_KEY", "deepseek-api-key", false));
    m_settings.providers.append(defaultConfig("openai", "OpenAI API", "openai", "OPENAI_ADMIN_KEY", "openai-admin-key", false));
    m_settings.providers.append(defaultConfig("anthropic", "Anthropic API", "anthropic", "ANTHROPIC_ADMIN_KEY", "anthropic-admin-key", false));
    m_settings.providers.append(defaultConfig("gemini", "Google AI Pro / Gemini API", "gemini", "", "", false));
    int i = 0;
    for (auto &p : m_settings.providers)
        p.order = i++;
}

bool Monitor::initialize(QString *error)
{
    const SettingsLoadResult loaded = m_settingsStore.loadWithInfo();
    m_settings = loaded.settings;
    m_configError = loaded.error;
    m_configBackup = loaded.backupPath;
    m_configWarnings = loaded.warnings;
    if (m_settings.providers.isEmpty()) {
        setupDefaultProviders();
        // A corrupt or unreadable config must be preserved before defaults replace it.
        const bool configNotPreserved = !m_configError.isEmpty() && m_configBackup.isEmpty();
        if (!m_readOnly && !configNotPreserved && !m_settingsStore.save(m_settings, error))
            return false;
    }
    QString histErr;
    if (m_readOnly) {
        // Read-only inspection: read an existing history database if present, never
        // create it, migrate it or prune it.
        m_history.openReadOnly(&histErr);
    } else {
        if (!m_history.open(&histErr)) {
            if (error)
                *error = QStringLiteral("history database: ") + histErr;
            return false;
        }
        m_history.prune(m_settings.historyRetentionDays);
    }
    // Restore cached snapshots for immediate display.
    const QJsonObject cached = m_history.loadSnapshotCache();
    for (const auto &v : cached.value("providers").toArray()) {
        const ProviderSnapshot s = ProviderSnapshot::fromJson(v.toObject());
        if (!s.id.isEmpty())
            m_snapshots.insert(s.id, s);
    }
    reloadProviders();
    return true;
}

void Monitor::reloadProviders()
{
    const QMap<QString, QJsonObject> prevConfigs = m_loadedConfigs;
    const QMap<QString, int> prevIntervals = m_loadedIntervals;
    const QMap<QString, qint64> prevNextDue = m_nextDue;
    const QMap<QString, int> prevErrorCount = m_errorCount;
    const QMap<QString, qint64> prevLastAttempt = m_lastAttempt;

    for (auto *p : m_providers)
        p->deleteLater();
    m_providers.clear();
    m_inFlight.clear();
    m_nextDue.clear();
    m_errorCount.clear();
    m_lastAttempt.clear();
    m_loadedConfigs.clear();
    m_loadedIntervals.clear();
    QSet<QString> enabled;
    auto configs = m_settings.providers;
    std::sort(configs.begin(), configs.end(), [](const ProviderConfig &a, const ProviderConfig &b) {
        return a.order < b.order;
    });
    for (const auto &cfg : configs) {
        if (!cfg.enabled)
            continue;
        enabled.insert(cfg.id);
        Provider *p = createProvider(cfg);
        if (!p)
            continue;
        m_providers.insert(cfg.id, p);
        const int interval = effectiveInterval(cfg);
        const QJsonObject cfgJson = cfg.toJson();
        m_loadedConfigs.insert(cfg.id, cfgJson);
        m_loadedIntervals.insert(cfg.id, interval);
        // Unrelated setting changes (theme, thresholds, exchange rates, budgets) must not
        // reset a provider's backoff or force an immediate network fetch while a retry is due.
        const bool unchanged = prevConfigs.value(cfg.id) == cfgJson
                               && prevIntervals.value(cfg.id, -1) == interval
                               && prevNextDue.contains(cfg.id);
        if (unchanged) {
            m_nextDue[cfg.id] = prevNextDue.value(cfg.id);
            m_errorCount[cfg.id] = prevErrorCount.value(cfg.id, 0);
            if (prevLastAttempt.contains(cfg.id))
                m_lastAttempt[cfg.id] = prevLastAttempt.value(cfg.id);
            continue;
        }
        const qint64 now = nowSecs();
        const auto it = m_snapshots.find(cfg.id);
        if (it != m_snapshots.end() && it->updatedAt.isValid()) {
            const qint64 age = now - it->updatedAt.toSecsSinceEpoch();
            // Use the cache for half of the refresh interval to respect provider rate limits.
            scheduleProvider(cfg.id, age >= qMax<qint64>(30, interval / 2));
        } else {
            scheduleProvider(cfg.id, true);
        }
    }
    for (auto it = m_snapshots.begin(); it != m_snapshots.end();) {
        if (!enabled.contains(it.key()))
            it = m_snapshots.erase(it);
        else
            ++it;
    }
}

Provider *Monitor::createProvider(const ProviderConfig &cfg)
{
    if (cfg.type == "opencode-go")
        return new OpenCodeGoProvider(cfg, &m_secrets, this);
    if (cfg.type == "openrouter")
        return new OpenRouterProvider(cfg, &m_secrets, this);
    if (cfg.type == "antigravity")
        return new AntigravityProvider(cfg, &m_secrets, this);
    if (cfg.type == "hermes")
        return new HermesProvider(cfg, &m_secrets, this);
    if (cfg.type == "github-copilot")
        return new CopilotProvider(cfg, &m_secrets, this);
    if (cfg.type == "codex")
        return new CodexProvider(cfg, &m_secrets, this);
    if (cfg.type == "claude-code")
        return new ClaudeCodeProvider(cfg, &m_secrets, this);
    if (cfg.type == "deepseek")
        return new DeepSeekProvider(cfg, &m_secrets, this);
    if (cfg.type == "openai")
        return new OpenAIProvider(cfg, &m_secrets, this);
    if (cfg.type == "anthropic")
        return new AnthropicProvider(cfg, &m_secrets, this);
    if (cfg.type == "gemini")
        return new GeminiProvider(cfg, &m_secrets, this);
    return nullptr;
}

void Monitor::scheduleProvider(const QString &id, bool immediate)
{
    const ProviderConfig *cfg = findConfig(id);
    if (!cfg)
        return;
    const qint64 now = nowSecs();
    if (immediate) {
        m_nextDue[id] = now;
    } else {
        m_nextDue[id] = now + effectiveInterval(*cfg);
    }
}

const ProviderConfig *Monitor::findConfig(const QString &id) const
{
    for (const auto &p : m_settings.providers) {
        if (p.id == id)
            return &p;
    }
    return nullptr;
}

void Monitor::start()
{
    m_lastTickWall = QDateTime::currentSecsSinceEpoch();
    m_timer.start();
    // Make the cached snapshot immediately available to CLI/applet callers.
    persistSnapshot();
    tick();
    emit snapshotChanged();
}

bool Monitor::updateSettings(const QJsonObject &settingsJson, QString *error)
{
    AppSettings next = AppSettings::fromJson(settingsJson);
    QString validationError;
    if (!next.validate(&validationError)) {
        if (error)
            *error = validationError;
        return false;
    }
    next = next.withDefaults();
    // Never accept secrets embedded in settings; keep existing defaults for identity fields.
    QSet<QString> seen;
    for (auto &p : next.providers) {
        if (p.type.isEmpty())
            p.type = p.id;
        if (p.id.isEmpty())
            p.id = p.type + "-" + QString::number(seen.size() + 1);
        while (seen.contains(p.id))
            p.id = p.id + "-2";
        seen.insert(p.id);
        if (p.name.isEmpty()) {
            for (const auto &v : providerTypesArray()) {
                if (v.toObject().value("type").toString() == p.type)
                    p.name = v.toObject().value("name").toString();
            }
        }
        if (p.secretKey.isEmpty()) {
            for (const auto &v : providerTypesArray()) {
                if (v.toObject().value("type").toString() == p.type)
                    p.secretKey = v.toObject().value("secretKey").toString();
            }
        }
        if (p.envVar.isEmpty()) {
            for (const auto &v : providerTypesArray()) {
                if (v.toObject().value("type").toString() == p.type)
                    p.envVar = v.toObject().value("envVar").toString();
            }
        }
    }
    if (!m_settingsStore.save(next, error))
        return false;
    m_settings = next;
    reloadProviders();
    // Keep cached snapshots consistent with new hidden/manual policy.
    for (auto it = m_snapshots.begin(); it != m_snapshots.end(); ++it) {
        if (const ProviderConfig *cfg = findConfig(it.key())) {
            applyPolicy(*it, *cfg);
            bool hasSecret = false;
            if (const Provider *prov = m_providers.value(it.key(), nullptr))
                hasSecret = prov->hasSecret();
            it->configured = configuredFor(*it, *cfg, hasSecret);
        }
    }
    emit snapshotChanged();
    return true;
}

void Monitor::applyPolicy(ProviderSnapshot &snap, const ProviderConfig &cfg) const
{
    for (auto &l : snap.limits) {
        if (cfg.hiddenLimits.contains(l.id) || cfg.hiddenLimits.contains(l.name))
            l.hidden = true;
    }
    // Manually entered subscription details (used when the provider exposes none).
    const QJsonObject ms = cfg.manualSubscription;
    const QString msName = ms.value("name").toString();
    const bool msEnabled = ms.value("enabled").toBool(!msName.isEmpty());
    if (msEnabled && !msName.isEmpty()) {
        SubscriptionInfo manual;
        manual.name = msName;
        manual.status = ms.value("status").toString("active");
        manual.hasPrice = ms.contains("price") && !ms.value("price").isNull();
        manual.price = ms.value("price").toDouble();
        manual.currency = ms.value("currency").toString("USD").toUpper();
        manual.billingPeriod = ms.value("billingPeriod").toString("monthly");
        manual.renewsAt = parseIso(ms.value("renewsAt").toString());
        manual.expiresAt = parseIso(ms.value("expiresAt").toString());
        manual.source = "manual";
        manual.note = ms.value("note").toString();
        bool usedManual = false;
        if (snap.subscription.source == "unavailable" || snap.subscription.name.isEmpty()) {
            snap.subscription = manual;
            usedManual = true;
        } else {
            if (!snap.subscription.hasPrice && manual.hasPrice) {
                snap.subscription.hasPrice = true;
                snap.subscription.price = manual.price;
                snap.subscription.currency = manual.currency;
                snap.subscription.billingPeriod = manual.billingPeriod;
                usedManual = true;
            }
            if (!snap.subscription.renewsAt.isValid() && manual.renewsAt.isValid()) {
                snap.subscription.renewsAt = manual.renewsAt;
                usedManual = true;
            }
            if (!snap.subscription.expiresAt.isValid() && manual.expiresAt.isValid()) {
                snap.subscription.expiresAt = manual.expiresAt;
                usedManual = true;
            }
            if (usedManual && snap.subscription.source == "auto")
                snap.subscription.source = "auto+manual";
            if (!manual.name.isEmpty() && snap.subscription.name.isEmpty())
                snap.subscription.name = manual.name;
        }
    }
    // User-defined monthly budget compared against actual cost data when currencies match.
    if (cfg.monthlyBudget > 0) {
        const QString currency = cfg.budgetCurrency.isEmpty() ? "USD" : cfg.budgetCurrency.toUpper();
        if (snap.hasCosts && snap.costCurrency.compare(currency, Qt::CaseInsensitive) == 0) {
            LimitInfo l = quotaLimit("budget-monthly", "Monthly budget", "budget", "monthly",
                                     currency.toLower(), snap.costMonth, cfg.monthlyBudget, {},
                                     "manual", "manual");
            l.note = "User-defined budget compared with reported costs";
            snap.limits.append(l);
        } else {
            snap.unavailable.append(QStringLiteral("budget: monthly budget set in %1 but actual cost data is unavailable or in another currency").arg(currency));
        }
    }
}

QJsonArray Monitor::providerTypesArray() const
{
    auto cap = [](bool u, bool r, bool reset, bool sub, bool cost, bool bal, bool tok, bool models, bool budgets) {
        Capability c;
        c.usage = u; c.remaining = r; c.reset = reset; c.subscription = sub; c.cost = cost;
        c.balance = bal; c.tokens = tok; c.models = models; c.budgets = budgets;
        return c.toJson();
    };
    auto make = [&](const QString &type, const QString &name, const QString &icon,
                    const QString &desc, bool requiresAuth, const QString &authHint,
                    const QString &envVar, const QString &secretKey, const QJsonObject &caps) {
        return QJsonObject{{"type", type}, {"name", name}, {"icon", icon}, {"description", desc},
                           {"requiresAuth", requiresAuth}, {"authHint", authHint},
                           {"envVar", envVar}, {"secretKey", secretKey}, {"capabilities", caps}};
    };
    return QJsonArray{
        make("opencode-go", "OpenCode Go", "opencode",
             "Go subscription windows from the official usage endpoint + local OpenCode session statistics.",
             true, "Existing OpenCode CLI login, OPENCODE_GO_API_KEY or a key file", "OPENCODE_GO_API_KEY",
             "opencode-go-api-key", cap(true, true, true, false, false, false, true, true, true)),
        make("openrouter", "OpenRouter", "openrouter",
             "Account balance, API key spending cap and daily/weekly/monthly key spend.",
             true, "OpenRouter API key (management/owner key for account balance)", "OPENROUTER_API_KEY",
             "openrouter-api-key", cap(true, true, false, false, true, true, false, false, true)),
        make("antigravity", "Google Antigravity", "antigravity",
             "Shared model-group limits read from the existing Antigravity CLI (`agy usage --json`).",
             true, "Existing Antigravity CLI login; installs to ~/.local/bin via the official installer", "", "",
             cap(true, true, true, true, false, false, false, false, true)),
        make("hermes", "Hermes Agent", "hermes",
             "Local Hermes statistics: tokens, models, providers, projects, active agents/tasks.",
             true, "Local ~/.hermes/state.db or a read-only Hermes dashboard API (URL + session token)", "", "",
             cap(false, false, false, false, true, false, true, true, true)),
        make("github-copilot", "GitHub Copilot", "copilot",
             "Monthly AI credits, tokens and per-model usage from the official GitHub billing API.",
             true, "GitHub PAT with Plan: read (fine-grained) or user billing scope", "GH_TOKEN",
             "github-token", cap(true, false, false, false, true, false, true, true, true)),
        make("codex", "ChatGPT / Codex", "codex",
             "ChatGPT plan rate-limit windows from Codex CLI OAuth session + local Codex session logs.",
             true, "Codex CLI login (run `codex login`)", "", "codex-token",
             cap(true, true, true, true, false, true, true, false, true)),
        make("claude-code", "Claude / Claude Code", "claude",
             "Claude plan limits from Claude Code OAuth session + local Claude Code logs.",
             true, "Claude Code login (run `claude` and sign in)", "", "claude-token",
             cap(true, true, true, true, true, false, true, true, true)),
        make("deepseek", "DeepSeek API", "deepseek",
             "Prepaid balance from the official /user/balance endpoint.",
             true, "DeepSeek API key", "DEEPSEEK_API_KEY", "deepseek-api-key",
             cap(false, false, false, false, false, true, false, false, true)),
        make("openai", "OpenAI API", "openai",
             "Organization API costs (Admin API key required; regular keys have no usage endpoint).",
             true, "OpenAI Admin API key (sk-admin-…)", "OPENAI_ADMIN_KEY", "openai-admin-key",
             cap(false, false, false, false, true, false, false, false, true)),
        make("anthropic", "Anthropic API", "anthropic",
             "Organization API cost report (Admin API key required).",
             true, "Anthropic Admin API key (sk-ant-admin-…)", "ANTHROPIC_ADMIN_KEY", "anthropic-admin-key",
             cap(false, false, false, false, true, false, false, false, true)),
        make("gemini", "Google AI Pro / Gemini API", "gemini",
             "No public usage/quota API exists; shows an explicit unavailable state instead of fabricated values.",
             false, "No automated auth; manual subscription entry supported", "", "",
             cap(false, false, false, false, false, false, false, false, true)),
    };
}

QJsonObject Monitor::providerTypes() const
{
    QJsonObject o;
    for (const auto &v : providerTypesArray())
        o.insert(v.toObject().value("type").toString(), v);
    return o;
}

QJsonObject Monitor::setupInfo() const
{
    auto expandHome = [](QString path) {
        if (path.startsWith("~/"))
            path = QDir::homePath() + path.mid(1);
        return path;
    };
    QString hermesDbPath;
    for (const auto &cfg : m_settings.providers) {
        if (cfg.type != "hermes")
            continue;
        const QString configured = cfg.options.value("dbPath").toString().trimmed();
        if (!configured.isEmpty()) {
            hermesDbPath = expandHome(configured);
            break;
        }
    }
    QJsonObject o = Detection::detectAll(hermesDbPath);
    o.insert("onboardingComplete", m_settings.onboardingComplete);
    QJsonObject providers;
    for (const auto &cfg : m_settings.providers) {
        QJsonObject p = o.value(cfg.type).toObject();
        p.insert("providerId", cfg.id);
        p.insert("enabled", cfg.enabled);
        if (cfg.type == "hermes") {
            const QString baseUrl = cfg.options.value("baseUrl").toString().trimmed();
            p.insert("baseUrl", baseUrl);
            p.insert("remoteConfigured", !baseUrl.isEmpty());
            const QString configuredDb = cfg.options.value("dbPath").toString().trimmed();
            if (!configuredDb.isEmpty()) {
                const QString dbPath = expandHome(configuredDb);
                p.insert("localDbFound", QFileInfo::exists(dbPath));
                p.insert("localDbPath", dbPath);
            }
        }
        const auto it = m_snapshots.constFind(cfg.id);
        bool hasSecret = false;
        if (const Provider *prov = m_providers.value(cfg.id, nullptr))
            hasSecret = prov->hasSecret();
        if (it != m_snapshots.constEnd())
            p.insert("configured", configuredFor(*it, cfg, hasSecret));
        else
            p.insert("configured", configuredFor(ProviderSnapshot{}, cfg, hasSecret));
        providers.insert(cfg.id, p);
    }
    o.insert("providers", providers);
    return o;
}

QString Monitor::useExistingAuth(const QString &providerId, QString *error)
{
    for (int i = 0; i < m_settings.providers.size(); ++i) {
        if (m_settings.providers[i].id != providerId)
            continue;
        if (m_settings.providers[i].type == QLatin1String("codex")) {
            const QString authFile = CodexAuth::resolveAuthFile(
                m_settings.providers[i].options.value(QStringLiteral("authFile")).toString());
            QJsonObject doc;
            QString loadError;
            CodexAuth::TokenInfo info;
            if (!QFileInfo::exists(authFile) || !CodexAuth::loadAuthFile(authFile, &doc, &loadError)
                || !CodexAuth::parseAuthDocument(doc, &info)) {
                if (error)
                    *error = QStringLiteral("no authorized Codex CLI ChatGPT session was found at %1").arg(authFile);
                return {};
            }
            // Use the CLI session in place (never copy rotating refresh tokens into a second store).
            QJsonObject opts = m_settings.providers[i].options;
            opts.insert(QStringLiteral("codexAuthSource"), QStringLiteral("cli"));
            m_settings.providers[i].options = opts;
            m_settings.providers[i].enabled = true;
            if (!m_settingsStore.save(m_settings, error))
                return {};
            reloadProviders();
            fetchProvider(providerId, false, true);
            emit snapshotChanged();
            return QStringLiteral("Using existing Codex CLI session at ") + authFile;
        }
        Provider *prov = m_providers.value(providerId, nullptr);
        if (!prov) {
            if (error)
                *error = QStringLiteral("provider not enabled");
            return {};
        }
        QString source;
        const QString key = prov->existingSecret(&source);
        if (key.isEmpty()) {
            if (error)
                *error = QStringLiteral("no existing authorized session was found");
            return {};
        }
        const QString result = setProviderSecret(providerId, key, error);
        if (result != "stored")
            return {};
        QString detail = QStringLiteral("Using existing authorization from ") + source;
        // Force a refresh with the newly stored credential.
        m_nextDue[providerId] = 0;
        fetchProvider(providerId, false, true);
        return detail;
    }
    if (error)
        *error = QStringLiteral("provider not found");
    return {};
}

QString Monitor::setCodexAuth(const QString &providerId, const QString &authJson, QString *error)
{
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(authJson.toUtf8(), &pe);
    CodexAuth::TokenInfo info;
    QString parseErr;
    if (!doc.isObject() || !CodexAuth::parseAuthDocument(doc.object(), &info, &parseErr)) {
        if (error)
            *error = parseErr.isEmpty() ? QStringLiteral("invalid ChatGPT session") : parseErr;
        return QStringLiteral("failed");
    }
    if (info.accessToken.isEmpty()) {
        if (error)
            *error = QStringLiteral("ChatGPT session has no access token");
        return QStringLiteral("failed");
    }
    for (int i = 0; i < m_settings.providers.size(); ++i) {
        if (m_settings.providers[i].id != providerId || m_settings.providers[i].type != QLatin1String("codex"))
            continue;
        ProviderConfig &cfg = m_settings.providers[i];
        if (cfg.secretKey.isEmpty())
            cfg.secretKey = QStringLiteral("codex-token");
        if (!m_secrets.set(cfg.secretKey, authJson, error))
            return QStringLiteral("failed");
        QJsonObject opts = cfg.options;
        opts.insert(QStringLiteral("codexAuthSource"), QStringLiteral("app"));
        cfg.options = opts;
        cfg.enabled = true;
        if (!m_settingsStore.save(m_settings, error))
            return QStringLiteral("secret stored but config save failed");
        reloadProviders();
        m_nextDue[providerId] = 0;
        fetchProvider(providerId, false, true);
        emit snapshotChanged();
        return QStringLiteral("stored");
    }
    if (error)
        *error = QStringLiteral("Codex provider not found");
    return QStringLiteral("failed");
}

bool Monitor::disconnectProvider(const QString &providerId, QString *error)
{
    for (int i = 0; i < m_settings.providers.size(); ++i) {
        ProviderConfig &cfg = m_settings.providers[i];
        if (cfg.id != providerId)
            continue;
        if (!cfg.secretKey.isEmpty()) {
            QString removeError;
            if (!m_secrets.remove(cfg.secretKey, &removeError)) {
                if (error)
                    *error = removeError.isEmpty() ? QStringLiteral("could not remove the stored secret")
                                                   : removeError;
                return false;
            }
        }
        cfg.enabled = false;
        if (cfg.type == QLatin1String("codex")) {
            QJsonObject opts = cfg.options;
            opts.insert(QStringLiteral("codexAuthSource"), QStringLiteral("none"));
            cfg.options = opts;
        }
        if (!m_settingsStore.save(m_settings, error))
            return false;
        m_snapshots.remove(providerId);
        reloadProviders();
        emit snapshotChanged();
        return true;
    }
    if (error)
        *error = QStringLiteral("provider not found");
    return false;
}

QJsonObject Monitor::subscriptionsView() const
{
    QJsonArray entries;
    QMap<QString, QPair<double, double>> totals; // currency -> monthly, yearly
    for (const auto &cfg : m_settings.providers) {
        if (!cfg.enabled)
            continue;
        const auto it = m_snapshots.constFind(cfg.id);
        if (it == m_snapshots.constEnd())
            continue;
        const ProviderSnapshot &s = *it;
        if (!s.configured)
            continue;
        const SubscriptionInfo &sub = s.subscription;
        QJsonObject e;
        e.insert("providerId", s.id);
        e.insert("providerName", s.name);
        e.insert("icon", s.icon);
        e.insert("subscription", sub.toJson());
        if (sub.renewsAt.isValid()) {
            const qint64 secs = QDateTime::currentDateTimeUtc().secsTo(sub.renewsAt);
            e.insert("daysUntilRenewal", secs / 86400.0);
        } else {
            e.insert("daysUntilRenewal", QJsonValue::Null);
        }
        if (sub.hasPrice && sub.price > 0) {
            double monthly = sub.price;
            if (sub.billingPeriod.compare("yearly", Qt::CaseInsensitive) == 0
                || sub.billingPeriod.compare("annual", Qt::CaseInsensitive) == 0)
                monthly = sub.price / 12.0;
            const double yearly = monthly * 12.0;
            e.insert("monthlyEquivalent", monthly);
            e.insert("yearlyEquivalent", yearly);
            auto &t = totals[sub.currency];
            t.first += monthly;
            t.second += yearly;
        }
        entries.append(e);
    }
    QJsonArray totalsArr;
    for (auto it = totals.begin(); it != totals.end(); ++it) {
        totalsArr.append(QJsonObject{{"currency", it.key()},
                                     {"monthly", it.value().first},
                                     {"yearly", it.value().second}});
    }
    QJsonObject out;
    out.insert("entries", entries);
    out.insert("totalsByCurrency", totalsArr);
    // Converted totals only when every used currency has an explicit user-provided rate.
    bool canConvert = !totals.isEmpty();
    double monthlyUsd = 0, yearlyUsd = 0;
    for (auto it = totals.begin(); it != totals.end(); ++it) {
        if (it.key() == "USD") {
            monthlyUsd += it.value().first;
            yearlyUsd += it.value().second;
            continue;
        }
        const auto rate = m_settings.exchangeRates.constFind(it.key());
        if (rate == m_settings.exchangeRates.constEnd() || rate.value() <= 0) {
            canConvert = false;
            break;
        }
        monthlyUsd += it.value().first * rate.value();
        yearlyUsd += it.value().second * rate.value();
    }
    if (canConvert) {
        out.insert("convertedUSD", QJsonObject{{"monthly", monthlyUsd}, {"yearly", yearlyUsd},
                                               {"estimated", true},
                                               {"note", "Converted with user-configured exchange rates"}});
    } else {
        out.insert("convertedUSD", QJsonValue::Null);
        out.insert("conversionNote", "Totals are kept per currency; configure exchange rates to convert");
    }
    return out;
}

QJsonArray Monitor::providersPayload(QDateTime *lastSync) const
{
    QJsonArray providers;
    QDateTime latest;
    auto configs = m_settings.providers;
    std::sort(configs.begin(), configs.end(), [](const ProviderConfig &a, const ProviderConfig &b) {
        return a.order < b.order;
    });
    for (const auto &cfg : configs) {
        if (!cfg.enabled)
            continue;
        const auto it = m_snapshots.constFind(cfg.id);
        if (it == m_snapshots.constEnd()) {
            ProviderSnapshot placeholder;
            placeholder.id = cfg.id;
            placeholder.type = cfg.type;
            placeholder.name = cfg.name;
            placeholder.icon = cfg.icon;
            placeholder.connection = "offline";
            placeholder.authStatus = "unknown";
            placeholder.source = "not fetched yet";
            placeholder.confidence = "unavailable";
            placeholder.updatedAt = {};
            bool hasSecret = false;
            if (const Provider *prov = m_providers.value(cfg.id, nullptr))
                hasSecret = prov->hasSecret();
            placeholder.configured = configuredFor(placeholder, cfg, hasSecret);
            providers.append(placeholder.toJson());
            continue;
        }
        if (!it->updatedAt.isValid() || it->updatedAt > latest)
            latest = it->updatedAt;
        providers.append(it->toJson());
    }
    if (lastSync)
        *lastSync = latest;
    return providers;
}

QJsonObject Monitor::snapshotPayload() const
{
    QJsonObject o;
    o.insert("app", "AI Usage Monitor");
    o.insert("version", QStringLiteral(AIUM_VERSION));
    o.insert("generatedAt", nowIso());
    o.insert("settings", m_settings.toJson());
    o.insert("providerTypes", providerTypes());
    QDateTime lastSync;
    o.insert("providers", providersPayload(&lastSync));
    o.insert("lastSync", lastSync.isValid() ? lastSync.toUTC().toString(Qt::ISODate) : QString());
    o.insert("subscriptions", subscriptionsView());
    return localizeSnapshotPayload(o, m_settings.language);
}

QJsonObject Monitor::appletPayload() const
{
    // Minimal deterministic payload for the Plasma applet: the applet only renders
    // providers plus threshold/remaining settings, and polls over D-Bus/cache.
    QJsonObject o;
    QDateTime lastSync;
    o.insert("providers", providersPayload(&lastSync));
    const QJsonObject fullSettings = m_settings.toJson();
    QJsonObject settings;
    for (const char *key : {"showRemaining", "warnThreshold", "highThreshold", "criticalThreshold"})
        settings.insert(QLatin1String(key), fullSettings.value(QLatin1String(key)));
    o.insert("settings", settings);
    o.insert("language", m_settings.language);
    o.insert("lastSync", lastSync.isValid() ? lastSync.toUTC().toString(Qt::ISODate) : QString());
    return localizeSnapshotPayload(o, m_settings.language);
}

QString Monitor::snapshotJsonString() const
{
    return QString::fromUtf8(QJsonDocument(snapshotPayload()).toJson(QJsonDocument::Indented));
}

QString Monitor::appletJsonString() const
{
    return QString::fromUtf8(QJsonDocument(appletPayload()).toJson(QJsonDocument::Compact));
}

QString Monitor::persistSnapshot()
{
    if (m_readOnly)
        return {};
    const QJsonObject payload = snapshotPayload();
    m_history.saveSnapshotCache(payload);
    const QString cachePath = SettingsStore::cacheDir() + "/snapshot.json";
    const QByteArray data = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    writePrivateFileAtomic(cachePath, data);
    return cachePath;
}

void Monitor::refreshAll(bool manual)
{
    for (auto it = m_providers.constBegin(); it != m_providers.constEnd(); ++it)
        fetchProvider(it.key(), manual, false);
}

QString Monitor::refreshProvider(const QString &id, bool manual)
{
    // Public manual refresh.
    return fetchProvider(id, manual, false);
}

QString Monitor::fetchProvider(const QString &id, bool manual, bool force)
{
    Provider *p = m_providers.value(id, nullptr);
    if (!p)
        return QStringLiteral("provider not enabled or not found");
    if (m_inFlight.value(id, false))
        return QStringLiteral("already refreshing");
    const qint64 now = nowSecs();
    if (manual && m_lastAttempt.contains(id) && now - m_lastAttempt.value(id) < 5)
        return QStringLiteral("rate limited: wait a few seconds before refreshing again");
    m_inFlight[id] = true;
    m_lastAttempt[id] = now;
    QPointer<Provider> guard(p);
    Provider::Done cb = [this, id, guard](const ProviderSnapshot &snap) {
        m_inFlight[id] = false;
        if (!guard || m_providers.value(id) != guard.data())
            return;
        handleSnapshot(snap);
    };
    p->fetch(cb);
    return QStringLiteral("refresh started");
}

void Monitor::handleSnapshot(const ProviderSnapshot &incoming)
{
    const ProviderConfig *cfg = findConfig(incoming.id);
    if (!cfg)
        return;
    ProviderSnapshot snap = incoming;
    applyPolicy(snap, *cfg);
    bool hasStoredSecret = false;
    if (Provider *prov = m_providers.value(snap.id, nullptr))
        hasStoredSecret = prov->hasSecret();
    snap.configured = configuredFor(snap, *cfg, hasStoredSecret);
    const auto prevIt = m_snapshots.constFind(snap.id);
    const bool hadPrev = prevIt != m_snapshots.constEnd();
    const ProviderSnapshot prev = hadPrev ? *prevIt : ProviderSnapshot();
    const ProviderSnapshot *prevPtr = hadPrev ? &prev : nullptr;
    if (snap.connection == QLatin1String("online") && snap.error.isEmpty())
        snap.lastSuccessAt = QDateTime::currentDateTimeUtc();
    else if (!snap.lastSuccessAt.isValid() && hadPrev)
        snap.lastSuccessAt = prev.lastSuccessAt;

    if (!m_readOnly) {
        const QVector<NotificationEvent> events = m_engine.evaluate(snap, *cfg, m_settings, prevPtr);
        for (const auto &e : events) {
            // Dedupe is confirmed only after a successful delivery; a failed send (for
            // example no notification daemon) leaves the event eligible for the next cycle.
            if (m_sender && m_sender->send(e)) {
                m_engine.confirmSent(e);
                m_notifyFailureLogged.remove(e.key);
            } else {
                ++m_notificationFailures;
                if (!m_notifyFailureLogged.contains(e.key)) {
                    m_notifyFailureLogged.insert(e.key);
                    qWarning("notification not delivered for %s: %s",
                             qPrintable(e.key), qPrintable(m_sender ? m_sender->lastError() : QString()));
                }
            }
            emit notification(e.title, e.body, e.key);
        }
    }

    m_snapshots.insert(snap.id, snap);
    if (!m_readOnly) {
        m_history.recordSnapshot(snap);
        m_history.prune(m_settings.historyRetentionDays);
    }

    const qint64 now = nowSecs();
    const int interval = effectiveInterval(*cfg);
    const QString errorText = snap.error.trimmed();
    const bool rateLimited = errorText.contains(QLatin1String("HTTP 429"))
                             || errorText.contains(QLatin1String("HTTP 403"))
                             || snap.retryAfterSeconds > 0;
    const bool failed = snap.connection == "error"
                        || (snap.connection == "degraded" && !errorText.isEmpty())
                        || rateLimited
                        || snap.authStatus == "unauthorized" || snap.authStatus == "expired"
                        || snap.authStatus == "missing_key" || snap.connection == "not_configured";
    if (failed) {
        const int n = m_errorCount.value(snap.id, 0) + 1;
        m_errorCount[snap.id] = n;
        qint64 due = now + backoffSeconds(interval, n);
        // Honour a server-provided Retry-After when it asks for a longer wait than backoff.
        if (snap.retryAfterSeconds > 0)
            due = qMax(due, now + qint64(snap.retryAfterSeconds));
        m_nextDue[snap.id] = due;
    } else {
        m_errorCount[snap.id] = 0;
        m_nextDue[snap.id] = now + interval;
    }
    if (!m_readOnly)
        persistSnapshot();
    emit snapshotChanged();
}

void Monitor::tick()
{
    if (!m_autoFetch)
        return;
    const qint64 wall = QDateTime::currentSecsSinceEpoch();
    if (m_lastTickWall > 0 && wall - m_lastTickWall > 30) {
        // System suspend/resume or clock jump: refresh all enabled providers.
        for (auto it = m_providers.constBegin(); it != m_providers.constEnd(); ++it)
            m_nextDue[it.key()] = 0;
    }
    m_lastTickWall = wall;
    const qint64 now = nowSecs();
    for (auto it = m_providers.constBegin(); it != m_providers.constEnd(); ++it) {
        const QString id = it.key();
        if (m_inFlight.value(id, false))
            continue;
        if (now >= m_nextDue.value(id, 0))
            fetchProvider(id, false, true);
    }
}

QJsonObject Monitor::historyStats(int days) const
{
    return m_history.historyStats(qBound(1, days, 3650));
}

bool Monitor::exportHistory(const QString &path, int days, QString *error) const
{
    return m_history.exportHistory(path, qBound(1, days, 3650), error);
}

QJsonObject Monitor::diagnostics() const
{
    QJsonObject o;
    o.insert("version", QStringLiteral(AIUM_VERSION));
    o.insert("configPath", m_settingsStore.configPath());
    o.insert("dataDir", SettingsStore::dataDir());
    o.insert("cacheDir", SettingsStore::cacheDir());
    o.insert("historyDb", m_history.path());
    o.insert("historyDbOpen", m_history.isOpen());
    o.insert("secretBackend", m_secrets.backendName());
    o.insert("persistentSecretBackend", m_secrets.persistentBackendAvailable());
    o.insert("dbusSession", QDBusConnection::sessionBus().isConnected());
    o.insert("notificationDaemon", NotificationSender::dbusAvailable());
    o.insert("notificationFailures", m_notificationFailures);
    o.insert("configError", m_configError);
    o.insert("configBackup", m_configBackup);
    QJsonArray configWarnings;
    for (const auto &w : m_configWarnings)
        configWarnings.append(w);
    o.insert("configWarnings", configWarnings);
    QJsonArray providers;
    for (const auto &cfg : m_settings.providers) {
        QJsonObject p;
        p.insert("id", cfg.id);
        p.insert("type", cfg.type);
        p.insert("name", cfg.name);
        p.insert("enabled", cfg.enabled);
        p.insert("envVar", cfg.envVar);
        const auto snapIt = m_snapshots.constFind(cfg.id);
        if (snapIt != m_snapshots.constEnd()) {
            p.insert("authStatus", snapIt->authStatus);
            p.insert("connection", snapIt->connection);
            p.insert("error", snapIt->error);
            p.insert("source", snapIt->source);
            p.insert("confidence", snapIt->confidence);
            p.insert("updatedAt", snapIt->updatedAt.isValid() ? snapIt->updatedAt.toUTC().toString(Qt::ISODate) : QString());
            p.insert("limitCount", snapIt->limits.size());
            p.insert("configured", snapIt->configured);
        }
        // Never expose secret values; only whether a source exists.
        if (Provider *prov = m_providers.value(cfg.id, nullptr)) {
            p.insert("secretSource", prov->secretSourceDescription());
            p.insert("hasSecret", prov->hasSecret());
        } else {
            p.insert("secretSource", "not enabled");
            p.insert("hasSecret", false);
        }
        providers.append(p);
    }
    o.insert("providers", providers);
    return localizeSnapshotPayload(o, m_settings.language);
}

QString Monitor::setProviderSecret(const QString &providerId, const QString &secret, QString *error)
{
    for (auto &p : m_settings.providers) {
        if (p.id != providerId)
            continue;
        if (p.secretKey.isEmpty())
            p.secretKey = providerId + "-api-key";
        if (m_secrets.set(p.secretKey, secret, error)) {
            if (!m_settingsStore.save(m_settings, error))
                return QStringLiteral("secret stored but config save failed");
            if (Provider *prov = m_providers.value(providerId, nullptr))
                prov->setConfig(p);
            return QStringLiteral("stored");
        }
        return QStringLiteral("failed");
    }
    if (error)
        *error = QStringLiteral("provider not found");
    return QStringLiteral("failed");
}

void Monitor::applyClearedSecretState(const ProviderConfig &cfg, Provider *prov)
{
    const bool hasSecret = prov && prov->hasSecret();
    auto it = m_snapshots.find(cfg.id);
    if (!hasSecret) {
        ProviderSnapshot s;
        s.id = cfg.id;
        s.type = cfg.type.isEmpty() ? cfg.id : cfg.type;
        s.name = cfg.name;
        s.icon = cfg.icon;
        if (it != m_snapshots.end()) {
            if (!it->name.isEmpty())
                s.name = it->name;
            if (!it->icon.isEmpty())
                s.icon = it->icon;
            s.lastSuccessAt = it->lastSuccessAt;
        }
        s.authStatus = QStringLiteral("missing_key");
        s.connection = QStringLiteral("not_configured");
        s.source = QStringLiteral("secret-store cleared");
        s.confidence = QStringLiteral("unavailable");
        s.error = QStringLiteral("API key was removed — configure a new credential");
        s.updatedAt = QDateTime::currentDateTimeUtc();
        s.configured = configuredFor(s, cfg, false);
        s.unavailable.append(QStringLiteral("usage: API key not configured"));
        m_snapshots.insert(cfg.id, s);
    } else if (it != m_snapshots.end()) {
        // Another credential source (environment, key file, CLI session) still exists.
        it->configured = configuredFor(*it, cfg, true);
    }
    persistSnapshot();
    emit snapshotChanged();
}

bool Monitor::removeProviderSecret(const QString &providerId, QString *error)
{
    if (error)
        error->clear();
    const ProviderConfig *cfg = findConfig(providerId);
    if (!cfg) {
        if (error)
            *error = QStringLiteral("provider not found");
        return false;
    }
    if (!cfg->secretKey.isEmpty()) {
        QString removeError;
        if (!m_secrets.remove(cfg->secretKey, &removeError)) {
            if (error)
                *error = removeError.isEmpty() ? QStringLiteral("could not remove the stored secret") : removeError;
            return false;
        }
    }
    Provider *prov = m_providers.value(providerId, nullptr);
    applyClearedSecretState(*cfg, prov);
    return true;
}

QString Monitor::addProvider(const QString &type, QString *error)
{
    const QJsonObject meta = providerTypes().value(type).toObject();
    if (meta.isEmpty()) {
        if (error)
            *error = QStringLiteral("unknown provider type: ") + type;
        return {};
    }
    QString id = type;
    int suffix = 2;
    while (findConfig(id)) {
        id = type + "-" + QString::number(suffix++);
    }
    ProviderConfig cfg;
    cfg.type = type;
    cfg.id = id;
    cfg.name = meta.value("name").toString();
    cfg.icon = meta.value("icon").toString();
    cfg.envVar = meta.value("envVar").toString();
    cfg.secretKey = meta.value("secretKey").toString();
    for (const auto &existing : m_settings.providers) {
        if (existing.secretKey == cfg.secretKey) {
            cfg.secretKey = meta.value("secretKey").toString() + "-" + id;
            break;
        }
    }
    if (type == QLatin1String("codex"))
        cfg.options.insert(QStringLiteral("codexAuthSource"), QStringLiteral("app"));
    cfg.enabled = true;
    int maxOrder = -1;
    for (const auto &p : m_settings.providers)
        maxOrder = qMax(maxOrder, p.order);
    cfg.order = maxOrder + 1;
    m_settings.providers.append(cfg);
    if (!m_settingsStore.save(m_settings, error)) {
        m_settings.providers.removeLast();
        return {};
    }
    reloadProviders();
    emit snapshotChanged();
    return id;
}

bool Monitor::removeProvider(const QString &id)
{
    for (int i = 0; i < m_settings.providers.size(); ++i) {
        if (m_settings.providers.at(i).id == id) {
            m_settings.providers.removeAt(i);
            if (!m_settingsStore.save(m_settings))
                return false;
            m_snapshots.remove(id);
            reloadProviders();
            emit snapshotChanged();
            return true;
        }
    }
    return false;
}

} // namespace aium
