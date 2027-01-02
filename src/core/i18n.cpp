#include "core/i18n.h"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QVector>

#include <algorithm>

static void aiumInitCoreResources()
{
    Q_INIT_RESOURCE(core_i18n);
}

namespace aium {

namespace {

const QHash<QString, QString> &catalogFor(const QString &language)
{
    static QHash<QString, QHash<QString, QString>> cache;
    const QString lang = normalizedLanguage(language);
    auto it = cache.find(lang);
    if (it != cache.end())
        return it.value();
    QHash<QString, QString> catalog;
    static bool resourcesReady = false;
    if (!resourcesReady) {
        aiumInitCoreResources();
        resourcesReady = true;
    }
    QFile file(QStringLiteral(":/aium-i18n/%1.json").arg(lang));
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject obj = QJsonDocument::fromJson(file.readAll()).object();
        for (auto it2 = obj.constBegin(); it2 != obj.constEnd(); ++it2)
            catalog.insert(it2.key(), it2.value().toString());
    }
    return cache.insert(lang, catalog).value();
}

QString applyArgs(QString text, const QStringList &args)
{
    const int count = qMin(args.size(), 9);
    for (int i = count - 1; i >= 0; --i) {
        const QString placeholder = QStringLiteral("%") + QString::number(i + 1);
        text.replace(placeholder, args.at(i));
    }
    return text;
}

// One English msg* template compiled into literal segments separated by
// consecutive %1..%N placeholders (N == parts.size() - 1).
struct MessagePattern {
    QString key;
    QStringList parts;
    int argCount = 0;
    int sourceLength = 0;
};

struct MessageIndex {
    QHash<QString, QString> exact; // English message -> key
    QVector<MessagePattern> patterns;
};

bool compileTemplate(const QString &text, MessagePattern *out)
{
    MessagePattern pattern;
    pattern.parts.append(QString());
    int nextPlaceholder = 1;
    for (int i = 0; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (ch == QLatin1Char('%') && i + 1 < text.size() && text.at(i + 1) >= QLatin1Char('1')
            && text.at(i + 1) <= QLatin1Char('9')) {
            const int number = text.at(i + 1).digitValue();
            if (number != nextPlaceholder)
                return false; // placeholders must be %1, %2, ... in order
            ++nextPlaceholder;
            pattern.parts.append(QString());
            ++i;
            continue;
        }
        pattern.parts.last().append(ch);
    }
    pattern.argCount = nextPlaceholder - 1;
    pattern.sourceLength = text.size();
    *out = pattern;
    return true;
}

const MessageIndex &messageIndexFor(const QString &language)
{
    static QHash<QString, MessageIndex> cache;
    const QString lang = normalizedLanguage(language);
    auto it = cache.find(lang);
    if (it != cache.end())
        return it.value();
    const QHash<QString, QString> &en = catalogFor(QStringLiteral("en"));
    MessageIndex index;
    for (auto it2 = en.constBegin(); it2 != en.constEnd(); ++it2) {
        if (!it2.key().startsWith(QLatin1String("msg")))
            continue;
        MessagePattern pattern;
        if (!compileTemplate(it2.value(), &pattern))
            continue;
        pattern.key = it2.key();
        if (pattern.argCount == 0)
            index.exact.insert(it2.value(), pattern.key);
        else
            index.patterns.append(pattern);
    }
    std::sort(index.patterns.begin(), index.patterns.end(), [](const MessagePattern &a, const MessagePattern &b) {
        if (a.sourceLength != b.sourceLength)
            return a.sourceLength > b.sourceLength;
        return a.key < b.key;
    });
    return cache.insert(lang, index).value();
}

QString localizeMessageDepth(const QString &language, const QString &text, int depth);

QString localizeMessageDepth(const QString &language, const QString &text, int depth)
{
    const QString lang = normalizedLanguage(language);
    if (lang == QLatin1String("en") || text.isEmpty() || depth > 3)
        return text;
    const MessageIndex &index = messageIndexFor(lang);
    if (!index.exact.isEmpty()) {
        const auto exactIt = index.exact.constFind(text);
        if (exactIt != index.exact.constEnd())
            return translationText(lang, exactIt.value());
    }
    for (const MessagePattern &pattern : index.patterns) {
        if (text.size() < pattern.sourceLength - 2 * pattern.argCount)
            continue;
        QStringList args;
        int pos = 0;
        const QString &first = pattern.parts.at(0);
        if (!first.isEmpty()) {
            if (!text.startsWith(first))
                continue;
            pos = first.size();
        }
        bool matched = true;
        for (int i = 1; i < pattern.parts.size(); ++i) {
            const QString &literal = pattern.parts.at(i);
            int found;
            if (literal.isEmpty()) {
                found = text.size();
            } else {
                found = text.indexOf(literal, pos);
                if (found < 0) {
                    matched = false;
                    break;
                }
            }
            args.append(text.mid(pos, found - pos));
            pos = found + literal.size();
        }
        if (!matched || pos != text.size())
            continue;
        for (QString &arg : args)
            arg = localizeMessageDepth(lang, arg, depth + 1);
        return translationText(lang, pattern.key, args);
    }
    return text;
}

const QHash<QString, QString> &limitNameKeyMap()
{
    static QHash<QString, QString> map;
    if (map.isEmpty()) {
        const QHash<QString, QString> &en = catalogFor(QStringLiteral("en"));
        for (auto it = en.constBegin(); it != en.constEnd(); ++it) {
            if (!it.key().startsWith(QLatin1String("limit")) || it.key() == QLatin1String("limits")
                || it.key() == QLatin1String("limitHistory"))
                continue;
            if (!it.value().isEmpty())
                map.insert(it.value(), it.key());
        }
    }
    return map;
}

QJsonValue localizeJsonValue(const QString &lang, const QJsonValue &value, bool asLimitName = false)
{
    if (!value.isString())
        return value;
    if (asLimitName)
        return localizeLimitName(lang, value.toString());
    return localizeMessageDepth(lang, value.toString(), 0);
}

void localizeStringArray(const QString &lang, QJsonObject &obj, const QString &field)
{
    if (!obj.value(field).isArray())
        return;
    QJsonArray source = obj.value(field).toArray();
    QJsonArray out;
    for (const QJsonValue &v : source)
        out.append(localizeJsonValue(lang, v));
    obj.insert(field, out);
}

void localizeSubscription(const QString &lang, QJsonObject &sub)
{
    if (sub.value("note").isString())
        sub.insert("note", localizeJsonValue(lang, sub.value("note")));
}

} // namespace

QString normalizedLanguage(const QString &language)
{
    return language.startsWith(QLatin1String("pl"), Qt::CaseInsensitive) ? QStringLiteral("pl")
                                                                           : QStringLiteral("en");
}

QString translationText(const QString &language, const QString &key, const QStringList &args)
{
    const QHash<QString, QString> &catalog = catalogFor(language);
    QString text = catalog.value(key);
    if (text.isEmpty()) {
        const QHash<QString, QString> &fallback = catalogFor(QStringLiteral("en"));
        text = fallback.value(key);
    }
    if (text.isEmpty())
        text = key;
    return applyArgs(text, args);
}

QString notificationText(const QString &language, const QString &key, const QStringList &args)
{
    return translationText(language, key, args);
}

QString localizeLimitName(const QString &language, const QString &name)
{
    const QString lang = normalizedLanguage(language);
    if (lang == QLatin1String("en") || name.isEmpty())
        return name;
    const QString key = limitNameKeyMap().value(name);
    if (!key.isEmpty())
        return translationText(lang, key);
    // Composite Antigravity names: "<group> — <window limit>".
    const QString separator = QStringLiteral(" — ");
    const int index = name.indexOf(separator);
    if (index > 0) {
        const QString left = name.left(index);
        const QString right = name.mid(index + separator.size());
        const QString translatedLeft = localizeLimitName(lang, left);
        QString translatedRight = localizeLimitName(lang, right);
        if (translatedRight != right && !translatedRight.isEmpty())
            translatedRight[0] = translatedRight.at(0).toLower();
        if (translatedLeft != left || translatedRight != right)
            return translatedLeft + separator + translatedRight;
    }
    return name;
}

QString localizeMessage(const QString &language, const QString &text)
{
    return localizeMessageDepth(language, text, 0);
}

QJsonObject localizeSnapshotPayload(const QJsonObject &payload, const QString &language)
{
    const QString lang = normalizedLanguage(language);
    if (lang == QLatin1String("en"))
        return payload;
    QJsonObject out = payload;

    if (out.value("conversionNote").isString())
        out.insert("conversionNote", localizeJsonValue(lang, out.value("conversionNote")));

    if (out.value("subscriptions").isObject()) {
        QJsonObject subscriptions = out.value("subscriptions").toObject();
        if (subscriptions.value("conversionNote").isString())
            subscriptions.insert("conversionNote", localizeJsonValue(lang, subscriptions.value("conversionNote")));
        if (subscriptions.value("convertedUSD").isObject()) {
            QJsonObject converted = subscriptions.value("convertedUSD").toObject();
            if (converted.value("note").isString())
                converted.insert("note", localizeJsonValue(lang, converted.value("note")));
            subscriptions.insert("convertedUSD", converted);
        }
        if (subscriptions.value("entries").isArray()) {
            QJsonArray entries;
            for (const QJsonValue &ev : subscriptions.value("entries").toArray()) {
                QJsonObject entry = ev.toObject();
                if (entry.value("subscription").isObject()) {
                    QJsonObject sub = entry.value("subscription").toObject();
                    localizeSubscription(lang, sub);
                    entry.insert("subscription", sub);
                }
                entries.append(entry);
            }
            subscriptions.insert("entries", entries);
        }
        out.insert("subscriptions", subscriptions);
    }

    if (out.value("providerTypes").isObject()) {
        QJsonObject types = out.value("providerTypes").toObject();
        for (auto it = types.begin(); it != types.end(); ++it) {
            if (!it.value().isObject())
                continue;
            QJsonObject meta = it.value().toObject();
            for (const char *field : {"description", "authHint"}) {
                if (meta.value(QLatin1String(field)).isString())
                    meta.insert(QLatin1String(field), localizeJsonValue(lang, meta.value(QLatin1String(field))));
            }
            it.value() = meta;
        }
        out.insert("providerTypes", types);
    }

    if (out.value("providers").isArray()) {
        QJsonArray providers;
        for (const QJsonValue &pv : out.value("providers").toArray()) {
            QJsonObject p = pv.toObject();
            if (p.value("error").isString())
                p.insert("error", localizeJsonValue(lang, p.value("error")));
            if (p.value("source").isString())
                p.insert("source", localizeJsonValue(lang, p.value("source")));
            localizeStringArray(lang, p, "details");
            localizeStringArray(lang, p, "unavailable");
            if (p.value("subscription").isObject()) {
                QJsonObject sub = p.value("subscription").toObject();
                localizeSubscription(lang, sub);
                p.insert("subscription", sub);
            }
            if (p.value("limits").isArray()) {
                QJsonArray limits;
                for (const QJsonValue &lv : p.value("limits").toArray()) {
                    QJsonObject l = lv.toObject();
                    if (l.value("name").isString())
                        l.insert("name", localizeJsonValue(lang, l.value("name"), true));
                    if (l.value("note").isString())
                        l.insert("note", localizeJsonValue(lang, l.value("note")));
                    limits.append(l);
                }
                p.insert("limits", limits);
            }
            providers.append(p);
        }
        out.insert("providers", providers);
    }
    return out;
}

} // namespace aium
