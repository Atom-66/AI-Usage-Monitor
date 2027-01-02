#pragma once

#include <QJsonObject>
#include <QString>
#include <QVector>

namespace aium::Detection {

// Finds the Antigravity CLI (agy) in PATH, the configured path, ~/.local/bin,
// Snap locations and other common user-space install locations.
QString findAntigravityCli(const QString &explicitPath = {});

// A safe bearer credential read from an existing OpenCode CLI authorization.
// For OAuth entries only the current access token is exposed (never the refresh
// token), and CLI files are never modified.
struct OpenCodeCredential {
    QString value;
    QString source;
};

// Reads existing authorized OpenCode CLI credentials, strictly read-only, in
// preference order: live v2 credential store (opencode.db) first, legacy
// auth.json second. Never logs or exposes the secret except to the caller.
QVector<OpenCodeCredential> existingOpenCodeCandidates();

// Reads an existing authorized OpenCode CLI key (prefers live v2 opencode.db),
// strictly read-only. Never logs or exposes the secret except to the caller.
QString existingOpenCodeKey(QString *source = nullptr);

QString existingOpenCodeSource();

// Existence checks for existing authorized CLI sessions / env variables.
bool codexAuthPresent();
QJsonObject codexSessionInfo();
bool claudeAuthPresent();
bool envPresent(const QString &name);

// hermesDbPath optionally overrides the default ~/.hermes/state.db path so a
// custom configured Hermes database is reported consistently.
QJsonObject detectAll(const QString &hermesDbPath = QString());

} // namespace aium::Detection