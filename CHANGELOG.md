# Changelog

All notable changes to AI Usage Monitor are documented in this file.

## 0.2.2 — 2026-12-22

### Changed
- UI polish without a rewrite: provider lists use in-place updates instead of rebuilding every row, refresh/test actions show immediate busy feedback, and the main window adapts its initial size to the available screen, including HiDPI scaling.
- Settings reorganised into Integrations / General / Diagnostics with consistent cards, grouped fields, compact tabs, collapsible advanced options, show/hide for secret fields and explicit loading states. Often-used provider actions are primary; technical fields are grouped and hidden by default.
- Responsive layouts across Usage, Subscriptions, History, Settings, Wizard and Provider detail: equal-width tabs, wrapping metadata, compact narrow-width labels, flexible cards and dialogs that fit smaller screens.
- History chart adds horizontal guides, a max-token scale, capped bar widths and hover details; subscription conversion totals are hidden when no conversion applies.
- Plasma 6 applet: theme-aware symbolic panel icon (kept separate from the full-colour app icon), popup that auto-sizes to its content and scrolls when needed, usage/remaining percentages consistent with the toggle, localised reset countdowns, clickable provider details and clearer action tooltips.
- Diagnostics tab shows issues as actionable rows, raw diagnostics are scrollable/copyable, and error text no longer ends with empty colon details.
- Website screenshots and version references refreshed for 0.2.2.

## 0.2.1 — 2026-12-22

### Fixed
- `test_providers` no longer assumes lowercase HTTP header spelling from Qt's network stack (Qt 6.12 emits `Authorization: Bearer ...`), so the Garuda installer's test step passes on current Qt 6.
- `install-garuda.sh` restarts `ai-usage-monitor-daemon.service` after installing, ensuring the new daemon binary is actually used on update instead of an already-running older process.

## 0.2.0 — 2026-12-22

### Added
- First-run setup wizard (auto-opened on fresh install and from the header/empty state): choose services, reuse detected CLI logins, enter only required keys, install missing components, test connections, and fill manual subscription fields. Settings can be reopened with `aium-app --wizard` or the ✨ header button.
- Unified provider management in Settings: status, authorization method, existing-session reuse, API key storage, component install/retry detection, login, test connection, re-authorization, account switching, disconnect/remove, and detailed diagnostics.
- Provider setup detection API (`aium-ctl setup-info`, D-Bus `setupInfo`) for OpenCode CLI sessions, Antigravity CLI (`agy`, including Snap paths), local Hermes DB, Codex/Claude Code sessions and API-key environment variables; exposes booleans/sources only, never secret values.
- Remote Hermes read-only integration: configurable HTTPS server URL (HTTP only for localhost/private LAN), read-only `GET /api/analytics/usage` and `/api/status`, browser sign-in using the official native PKCE flow (`/auth/native/authorize` → loopback callback → `/auth/native/token`), automatic refresh-token rotation, tokens stored only in KWallet/Secret Service. No Hermes address is hardcoded and no databases are exposed or copied.
- OpenRouter setup guidance: secured API key field, key page link, automatic validation on save/test, scope note, and clear connected/error status.
- Antigravity CLI manager: finds `agy` outside `PATH`, installs the official CLI on user confirmation (no admin rights), refreshes detection, and starts official `agy login`.
- Compact icon-only header actions with tooltips; Polish/English UI consistency; single source for status/error messages.

### Changed
- Main Usage view shows only configured services; unconfigured providers no longer occupy space or show duplicate errors. Technical diagnostics stay in Settings.
- Provider rows/cards and detail views are more compact; duplicate provider names/source/percent labels were removed; remaining/used values are distinct and toggle-aware.
- Subscriptions view lists only configured providers and uses clearer plan/currency wording.
- Plasma 6 applet rebuilt around PlasmaComponents 3 / Kirigami: native pin toggle (`Pin panel`), working Settings action via `Plasmoid.internalAction("configure")`, theme-aware icons/colors, compact header with icon tooltips, configured-only provider list, usage bars with reset countdowns, “Add provider”/setup-wizard entry, and Polish labels for limits/statuses.
- Package metadata, PKGBUILD and RPM spec bumped to 0.2.0; tests now cover i18n parity and remote Hermes parsing/auth plus setup flow.

## 0.1.0 — 2026-12-22

Initial functional release.

### Added

- Modular C++20 / Qt 6 backend with a provider capability model and shared snapshot data model.
- Verified live integrations:
  - OpenCode Go subscription windows (rolling 5-hour, weekly, monthly) with reset times, available model list and local OpenCode session statistics.
  - Google Antigravity / Google AI Pro quotas from the existing Antigravity CLI (`agy usage --json`), including separate Gemini and Claude/GPT shared pools.
  - GitHub Copilot monthly AI credits, tokens and per-model usage from the official GitHub billing API.
  - Hermes Agent local statistics: tokens and cost by model/provider/project, active sessions/tasks.
- Credential-ready integrations following documented official APIs:
  - OpenRouter credits, API key spend caps and budgets.
  - DeepSeek API balance.
  - OpenAI organization costs (Admin API key).
  - Anthropic organization cost report (Admin API key).
  - ChatGPT / Codex usage from an existing Codex CLI OAuth session plus local Codex logs.
  - Claude / Claude Code plan limits from an existing Claude Code OAuth session plus local logs.
  - Google AI Pro / Gemini API explicit unavailable state (no public usage API; no fabricated values).
- Session D-Bus daemon (`aium-daemon`), CLI (`aium-ctl`), standalone system tray app (`aium-app`) and native KDE Plasma 6 applet package (`io.github.atom66.aiusagemonitor`).
- Compact UI with provider cards, non-interactive limit bars, configurable thresholds, used/remaining switch, detail view, subscriptions manager with manual entry, history/forecast view and settings window.
- SQLite history with retention, JSON export, notification deduplication with threshold/reset/renewal/low-balance/auth alerts.
- English (default) and Polish translations.
- GPL-3.0-or-later license, CMake build, CTest unit tests, CPack DEB/RPM/TGZ packaging, GitHub Actions CI and release workflow.
