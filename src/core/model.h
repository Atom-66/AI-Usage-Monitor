#pragma once

#include <QDate>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace aium {

struct Capability {
    bool usage = false;         // subscription/window usage available
    bool remaining = false;     // remaining amount or percent available
    bool reset = false;         // reset timestamps available
    bool subscription = false;  // subscription name/price/renewal from provider
    bool cost = false;          // actual costs
    bool balance = false;       // prepaid balance
    bool tokens = false;        // token counts
    bool models = false;        // per-model breakdown
    bool budgets = false;       // user-defined budgets supported

    QJsonObject toJson() const;
    static Capability fromJson(const QJsonObject &o);
};

struct LimitInfo {
    QString id;
    QString name;
    QString scope;       // subscription | api_key | budget | balance | cost
    QString window;      // rolling | 5h | daily | weekly | monthly | total | custom
    QString unit;        // percent | usd | tokens | credits | requests
    QString source;      // live | local | manual | estimate
    QString confidence;  // high | medium | low | manual | estimate | unavailable
    bool hasUsed = false;
    bool hasRemaining = false;
    bool hasMax = false;
    bool hasPercent = false;
    double used = 0.0;
    double remaining = 0.0;
    double max = 0.0;
    double percent = 0.0;
    QDateTime resetsAt;
    QString note;
    bool hidden = false;

    QJsonObject toJson() const;
    static LimitInfo fromJson(const QJsonObject &o);
};

struct ModelUsage {
    QString model;
    qint64 inputTokens = 0;
    qint64 outputTokens = 0;
    qint64 requests = 0;
    double cost = 0.0;
    QString currency;

    QJsonObject toJson() const;
    static ModelUsage fromJson(const QJsonObject &o);
};

struct DailyPoint {
    QDate date;
    QString model;
    qint64 inputTokens = 0;
    qint64 outputTokens = 0;
    qint64 requests = 0;
    double cost = 0.0;
    QString currency;

    QJsonObject toJson() const;
    static DailyPoint fromJson(const QJsonObject &o);
};

struct SubscriptionInfo {
    QString name;
    QString status = "unknown";   // active | past_due | canceled | unknown
    bool hasPrice = false;
    double price = 0.0;
    QString currency = "USD";
    QString billingPeriod = "monthly";
    QDateTime renewsAt;
    QDateTime expiresAt;
    QString source = "unavailable"; // auto | manual | unavailable
    QString note;

    QJsonObject toJson() const;
    static SubscriptionInfo fromJson(const QJsonObject &o);
};

struct ProviderSnapshot {
    QString id;
    QString type;
    QString name;
    QString icon;
    QString account;
    QString plan;
    QString authStatus = "unknown";  // authorized | unauthorized | expired | missing_key | unknown
    QString connection = "offline";  // online | offline | error | degraded | not_configured
    QString error;
    int retryAfterSeconds = 0;       // transient hint from Retry-After (not persisted)
    QDateTime lastSuccessAt;
    QDateTime updatedAt;
    QString source;
    QString confidence = "unknown";
    bool configured = false;
    SubscriptionInfo subscription;
    QVector<LimitInfo> limits;
    QVector<ModelUsage> models;
    QVector<DailyPoint> daily;
    QVector<QString> unavailable;
    QVector<QString> details;
    QJsonObject extras;
    Capability capabilities;

    bool hasBalance = false;
    double balanceAmount = 0.0;
    QString balanceCurrency = "USD";
    QString balanceSource;

    bool hasCosts = false;
    bool hasCostToday = true;   // false when the provider only reports monthly totals
    bool hasCostWeek = true;    // false when the provider only reports monthly totals
    double costToday = 0.0;
    double costWeek = 0.0;
    double costMonth = 0.0;
    QString costCurrency = "USD";

    bool hasTokens = false;
    qint64 inputTokens = 0;
    qint64 outputTokens = 0;
    qint64 cacheReadTokens = 0;
    qint64 cacheCreationTokens = 0;
    qint64 reasoningTokens = 0;
    qint64 requests = 0;

    QJsonObject toJson() const;
    static ProviderSnapshot fromJson(const QJsonObject &o);
};

struct ProviderConfig {
    QString id;
    QString type;
    QString name;
    QString icon;
    QString accountLabel;
    QString secretKey;       // key name in secret store or env; never contains the secret
    bool enabled = true;
    bool useEnvironment = false;
    QString envVar;          // env var to read a key from when useEnvironment is true
    QJsonObject options;     // base URLs, CLI paths, db paths, token refs
    QJsonObject manualSubscription;
    QSet<QString> hiddenLimits;
    double refreshSeconds = 0.0; // 0 = global
    QJsonObject notifications;   // per-provider overrides
    double monthlyBudget = 0.0;
    QString budgetCurrency = "USD";
    double lowBalanceThreshold = 0.0;
    int order = 0;

    QJsonObject toJson() const;
    static ProviderConfig fromJson(const QJsonObject &o);
};

struct AppSettings {
    QString language = "en";
    int refreshSeconds = 300;
    int historyRetentionDays = 90;
    bool notificationsEnabled = true;
    bool showRemaining = false;
    bool showPercentInPanel = false;
    QString panelProviderId;
    QString panelLimitId;
    int warnThreshold = 60;
    int highThreshold = 80;
    int criticalThreshold = 95;
    bool autostart = false;
    bool onboardingComplete = false;
    QString theme = "system";
    QMap<QString, double> exchangeRates; // currency -> USD
    QVector<ProviderConfig> providers;

    QJsonObject toJson() const;
    static AppSettings fromJson(const QJsonObject &o);
    // Normalizes out-of-range values to safe defaults and reports every change in warnings.
    AppSettings withDefaults(QStringList *warnings = nullptr) const;
    // Strict range check: rejects invalid values instead of silently rewriting them.
    bool validate(QString *error = nullptr) const;
};

struct HistoryStats {
    QJsonObject toJson() const;
};

QString nowIso();
// Parses ISO 8601. Timestamps with an explicit offset (Z or ±hh:mm) are converted to UTC;
// naive timestamps (no offset) are interpreted as system local time and then converted to UTC.
QDateTime parseIso(const QString &s);
QString colorForPercent(double percent, int warnAt, int highAt, int criticalAt);
QString formatDuration(qint64 seconds);
QString limitDisplayName(const LimitInfo &l);

} // namespace aium
