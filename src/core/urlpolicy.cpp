#include "core/urlpolicy.h"

#include <QHostAddress>

namespace aium {

namespace {

int effectivePort(const QUrl &url)
{
    if (url.port() >= 0)
        return url.port();
    const QString scheme = url.scheme().toLower();
    if (scheme == QLatin1String("https"))
        return 443;
    if (scheme == QLatin1String("http"))
        return 80;
    return -1;
}

bool privateHttpHost(const QString &host)
{
    QString h = host.trimmed().toLower();
    if (h.endsWith('.'))
        h.chop(1);
    if (h.isEmpty())
        return false;
    if (h == QLatin1String("localhost") || h.endsWith(QLatin1String(".localhost")))
        return true;
    QHostAddress addr;
    if (!addr.setAddress(h))
        return false;
    if (addr.protocol() == QAbstractSocket::IPv4Protocol) {
        const quint32 v4 = addr.toIPv4Address();
        const quint32 a = (v4 >> 24) & 0xff;
        const quint32 b = (v4 >> 16) & 0xff;
        if (a == 127)
            return true;
        if (a == 10)
            return true;
        if (a == 192 && b == 168)
            return true;
        if (a == 172 && b >= 16 && b <= 31)
            return true;
        if (a == 169 && b == 254)
            return true;
        return false;
    }
    if (addr.protocol() == QAbstractSocket::IPv6Protocol) {
        if (addr.isLoopback())
            return true;
        if (addr.isLinkLocal())
            return true;
        const Q_IPV6ADDR bytes = addr.toIPv6Address();
        // Unique local addresses fc00::/7.
        if ((bytes[0] & 0xfe) == 0xfc)
            return true;
        // IPv4-mapped loopback/private addresses ::ffff:a.b.c.d.
        bool mapped = true;
        for (int i = 0; i < 10; ++i) {
            if (bytes[i] != 0) {
                mapped = false;
                break;
            }
        }
        if (mapped && bytes[10] == 0xff && bytes[11] == 0xff) {
            const quint32 v4 = (quint32(bytes[12]) << 24) | (quint32(bytes[13]) << 16)
                               | (quint32(bytes[14]) << 8) | quint32(bytes[15]);
            const quint32 a = (v4 >> 24) & 0xff;
            const quint32 b = (v4 >> 16) & 0xff;
            return a == 127 || a == 10 || (a == 192 && b == 168)
                   || (a == 172 && b >= 16 && b <= 31) || (a == 169 && b == 254);
        }
        return false;
    }
    return false;
}

} // namespace

bool serviceUrlAllowed(const QUrl &url)
{
    if (!url.isValid())
        return false;
    if (!url.userName().isEmpty() || !url.password().isEmpty())
        return false;
    const QString scheme = url.scheme().toLower();
    if (scheme != QLatin1String("https") && scheme != QLatin1String("http"))
        return false;
    if (url.host().isEmpty())
        return false;
    if (scheme == QLatin1String("https"))
        return true;
    return privateHttpHost(url.host());
}

bool serviceUrlAllowed(const QString &url)
{
    return serviceUrlAllowed(QUrl(url.trimmed()));
}

bool sameServiceOrigin(const QUrl &baseUrl, const QUrl &redirectUrl)
{
    if (!serviceUrlAllowed(baseUrl) || !serviceUrlAllowed(redirectUrl))
        return false;
    if (baseUrl.scheme().toLower() != redirectUrl.scheme().toLower())
        return false;
    if (baseUrl.host().compare(redirectUrl.host(), Qt::CaseInsensitive) != 0)
        return false;
    return effectivePort(baseUrl) == effectivePort(redirectUrl);
}

QString serviceUrlRejection(const QString &url)
{
    const QUrl u(url.trimmed());
    if (!u.isValid() || u.host().isEmpty())
        return QStringLiteral("invalid URL");
    if (!u.userName().isEmpty() || !u.password().isEmpty())
        return QStringLiteral("URL must not contain credentials");
    const QString scheme = u.scheme().toLower();
    if (scheme != QLatin1String("https") && scheme != QLatin1String("http"))
        return QStringLiteral("URL scheme must be https (or http on localhost/private LAN)");
    if (scheme == QLatin1String("http") && !privateHttpHost(u.host()))
        return QStringLiteral("URL must use https (http is only allowed on localhost/private LAN)");
    return {};
}

} // namespace aium
