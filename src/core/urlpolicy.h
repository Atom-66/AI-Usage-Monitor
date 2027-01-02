#pragma once

#include <QString>
#include <QUrl>

namespace aium {

// True when the URL may receive credentials or OAuth device-flow requests.
// https is always allowed; http only for loopback and private LAN hosts.
// Other schemes, missing hosts and embedded userinfo are rejected.
bool serviceUrlAllowed(const QUrl &url);
bool serviceUrlAllowed(const QString &url);

// True when redirectUrl resolves to the same origin as baseUrl (scheme, host and
// effective port) and is itself an allowed service URL. Used to verify server
// supplied verification_uri values against the configured console URL.
bool sameServiceOrigin(const QUrl &baseUrl, const QUrl &redirectUrl);

// Human-readable reason for a rejected URL (never includes credentials because
// userinfo is rejected up front).
QString serviceUrlRejection(const QString &url);

} // namespace aium
