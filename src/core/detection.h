#pragma once

#include <QJsonObject>
#include <QString>

namespace aium::Detection {

// Finds the Antigravity CLI (agy) in PATH, the configured path, ~/.local/bin,
// Snap locations and other common user-space install locations.
QString findAntigravityCli(const QString &explicitPath = {});

// Reads an existing authorized OpenCode CLI key (auth.json or opencode.db),
// strictly read-only. Never logs or exposes the secret except to the caller.
QString existingOpenCodeKey(QString *source = nullptr);

QString existingOpenCodeSource();

// Existence checks for existing authorized CLI sessions / env variables.
bool codexAuthPresent();
bool claudeAuthPresent();
bool envPresent(const QString &name);

QJsonObject detectAll();

} // namespace aium::Detection
