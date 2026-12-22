#pragma once

#include "core/model.h"

#include <cmath>
#include <QTimeZone>

namespace aium {

inline LimitInfo percentLimit(const QString &id, const QString &name, const QString &scope,
                              const QString &window, double usedPercent,
                              const QDateTime &resetsAt, const QString &source,
                              const QString &confidence = QStringLiteral("high"))
{
    LimitInfo l;
    l.id = id;
    l.name = name;
    l.scope = scope;
    l.window = window;
    l.unit = "percent";
    l.source = source;
    l.confidence = confidence;
    const double clamped = std::isfinite(usedPercent) ? qBound(0.0, usedPercent, 100.0) : 0.0;
    l.hasUsed = true;
    l.hasMax = true;
    l.hasRemaining = true;
    l.hasPercent = true;
    l.used = clamped;
    l.max = 100.0;
    l.remaining = 100.0 - clamped;
    l.percent = clamped;
    l.resetsAt = resetsAt;
    return l;
}

inline LimitInfo quotaLimit(const QString &id, const QString &name, const QString &scope,
                            const QString &window, const QString &unit, double used, double max,
                            const QDateTime &resetsAt, const QString &source,
                            const QString &confidence = QStringLiteral("high"))
{
    LimitInfo l;
    l.id = id;
    l.name = name;
    l.scope = scope;
    l.window = window;
    l.unit = unit;
    l.source = source;
    l.confidence = confidence;
    l.hasUsed = true;
    l.hasMax = true;
    l.hasRemaining = true;
    l.used = used;
    l.max = max;
    l.remaining = qMax(0.0, max - used);
    if (max > 0) {
        l.hasPercent = true;
        l.percent = qBound(0.0, used / max * 100.0, 100.0);
    }
    l.resetsAt = resetsAt;
    return l;
}

inline QDateTime parseResetValue(const QJsonValue &v)
{
    if (v.isDouble()) {
        const qint64 n = qint64(v.toDouble());
        return QDateTime::fromSecsSinceEpoch(n > 100000000000LL ? n / 1000 : n, QTimeZone::utc());
    }
    if (v.isString())
        return parseIso(v.toString());
    return {};
}

} // namespace aium
