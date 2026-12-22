# Changelog

All notable changes to AI Usage Monitor are documented in this file.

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
