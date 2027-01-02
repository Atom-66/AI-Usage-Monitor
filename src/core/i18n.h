#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace aium {

// Normalizes a language setting to the catalog code ("en" or "pl").
QString normalizedLanguage(const QString &language);

// Looks up a text key from the embedded i18n/<lang>.json catalog.
// Unknown languages fall back to English; missing keys fall back to the key itself.
// Placeholders %1..%9 are replaced with args.
QString translationText(const QString &language, const QString &key, const QStringList &args = {});

// Backwards-compatible alias used by the notification engine.
QString notificationText(const QString &language, const QString &key, const QStringList &args = {});

// Translates a known English limit name (e.g. "Weekly limit") through the limit* i18n keys.
QString localizeLimitName(const QString &language, const QString &name);

// Translates a user-visible backend message (provider errors, details, unavailable
// reasons, notes, provider type descriptions) by matching it against the English
// msg* catalog templates in i18n/en.json. Unknown messages stay unchanged.
QString localizeMessage(const QString &language, const QString &text);

// Returns a copy of the snapshot payload with user-visible backend strings
// (errors, notes, details, unavailable reasons, conversion notes, limit names,
// provider type descriptions) localized for the given language. English payloads
// and raw identifiers stay untouched.
QJsonObject localizeSnapshotPayload(const QJsonObject &payload, const QString &language);

} // namespace aium
