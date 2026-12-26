# Architecture

AI Usage Monitor is a native Linux application (primary target: KDE Plasma 6) built
with C++20, Qt 6, QML/Qt Quick, D-Bus, SQLite and KWallet/Secret Service integration.

## Components

```
┌──────────────────────────┐      ┌──────────────────────────┐
│ Plasma 6 applet          │      │ Standalone app (tray)    │
│ QML + Plasma Components  │      │ Qt Quick Controls        │
└────────────┬─────────────┘      └────────────┬─────────────┘
             │ aium-ctl / D-Bus                │ D-Bus (or in-process fallback)
             ▼                                 ▼
┌────────────────────────────────────────────────────────────┐
│ aium-daemon (session D-Bus io.github.atom66.AIUsageMonitor)│
│  Monitor: scheduler, cache, backoff, policies, notifications│
│  ┌──────────────┬───────────────┬───────────────────────┐  │
│  │ Provider reg.│ HistoryStore  │ SecretStore           │  │
│  │ (plugins)    │ (SQLite)      │ (KWallet/Secret Svc)  │  │
│  └──────┬───────┴───────────────┴───────────────────────┘  │
└─────────┼──────────────────────────────────────────────────┘
          ▼
  Providers: OpenCode Go, OpenRouter, Antigravity, Hermes, GitHub Copilot,
  Codex, Claude Code, DeepSeek, OpenAI Admin, Anthropic Admin, Gemini (unavailable)
```

The monitoring backend is independent from the UI. All providers live in
`src/providers/` and derive from `Provider` (`src/core/provider.h`), implementing
`type()`, `displayName()`, `declaredCapabilities()` and `fetch()`. A provider returns a
`ProviderSnapshot` with limits, tokens, models, daily history, unavailable reasons,
source and confidence. New providers only need a new class + a registration case in
`Monitor::createProvider()` and metadata in `Monitor::providerTypesArray()`; no UI or
storage changes are needed.

## Data model (`src/core/model.h`)

- **LimitInfo**: unique id, display name, scope (`subscription`, `api_key`, `budget`,
  `cost`, `balance`), window (`rolling`, `daily`, `weekly`, `monthly`, `total`,
  `custom`), unit, used/remaining/maximum (each with an explicit `has*` flag so missing
  values are never rendered as 0), percent, reset time, source and confidence.
- **ProviderSnapshot**: provider identity, account, plan, auth status, connection
  state, error, last sync, subscription info, limits, balance, costs, token counters,
  models, daily series, details, unavailable fields, extras, capabilities.
- **ProviderConfig**: provider id/type/display name, account label, enabled flag, secret
  reference (never the secret itself), options (base URLs, CLI/database paths, key
  files), manual subscription data, hidden limit ids, refresh override, notification
  settings, budgets, low-balance threshold, order.
- **AppSettings**: language (English default, Polish), refresh interval, retention,
  thresholds (defaults 60/80/95%), used/remaining default, panel selection, theme,
  autostart, notifications, exchange rates and provider list.

Capabilities tell the UI what a provider can actually report; data that a provider
cannot supply is listed in `unavailable` with a reason.

## Scheduling, cache and reliability

- `Monitor` polls every 5 s tick; each provider has a next-due timestamp.
- Default interval: 300 s; configurable globally and per provider (minimum 30 s).
- Manual refresh honours a 5-second per-provider rate limit and ignores concurrent
  requests for the same provider.
- Failures use exponential backoff: `interval * 2^(failures-1)`, capped at 1800 s.
- Snapshots are cached in SQLite and in `~/.cache/ai-usage-monitor/snapshot.json`; the
  cache is served immediately on startup (and reused for half the refresh interval to
  respect provider limits).
- A wall-clock jump > 30 s (suspend/resume) schedules an immediate refresh.
- The Plasma applet does not re-run providers itself: it polls `aium-ctl applet-json`
  (daemon D-Bus with 1.2 s timeout, then cache file only), skips parsing/rebuilding
  UI when the payload is unchanged, and backs off on failures (60 s → 120 s → 300 s).
  The countdown refresh timer runs only while the popup is expanded.
- The daemon user unit is run with `Nice=5`, `CPUQuota=20%`, `MemoryHigh=192M`,
  `MemoryMax=256M`, `RestartSec=10` and a 5-restarts/300 s start limit.
- Countdowns and “last sync” are computed locally from timestamps; no API calls are
  needed for the countdown.
- History retention prunes `limit_history` and `daily_usage` older than the configured
  number of days (default 90).

## History and statistics

`HistoryStore` (SQLite, `~/.local/share/ai-usage-monitor/history.db`) stores:

- `limit_history(provider_id, limit_id, ts, percent, used, max, unit, source, resets_at)`
- `daily_usage(provider_id, day, model, input_tokens, output_tokens, requests, cost, currency)`
- `snapshot_cache(key, json, updated_at)`
- `notifications(key, sent_at)` for deduplication.

`historyStats(days)` aggregates daily, per-provider and per-model series, limit history
series and a linear burn-rate forecast for the current reset period. Forecasts are
always marked `estimated: true` and never shown as facts. JSON export is available
from the History view and `aium-ctl export`.

## Notifications

`NotificationEngine` evaluates thresholds (default 80% warning, 95% critical, 100%
exhausted), budget limits, limit resets (detected by a changed `resetsAt` after ≥80%
usage), low balance, upcoming renewal (≤3 days) and loss of authorization. Each event
has a stable dedupe key stored in SQLite, so the same alert is sent once per reset
period/day. Events are sent through the freedesktop notification D-Bus service
(`org.freedesktop.Notifications`), available in KDE Plasma and other desktops; alerts
are configurable per provider.

## D-Bus API

Service `io.github.atom66.AIUsageMonitor`, object `/io/github/atom66/AIUsageMonitor`:

- `snapshotJson()` — full UI payload (providers, settings, subscriptions, types)
- `appletJson()` — compact deterministic payload for the Plasma applet
  (`providers`, applet threshold/remaining settings, `lastSync`)
- `refreshAll()`, `refreshProvider(id)`
- `historyJson(days)`, `subscriptionsJson()`, `diagnosticsJson()`
- `settingsJson()`, `setSettingsJson(json)`
- `setSecret(id, secret)`, `clearSecret(id)` — stored via SecretStore
- `addProvider(type)`, `removeProvider(id)`
- `exportHistory(days, path)`, `quit()`
- signals `snapshotChanged()`, `notification(title, body, key)`

The standalone app uses D-Bus when the daemon is running and falls back to an
in-process `Monitor` otherwise. The Plasma applet invokes `aium-ctl applet-json`
via Plasma's executable data engine, which queries the daemon with a short timeout
and falls back to the cache file; it never starts a direct provider refresh. Polling
has a single in-flight guard, a watchdog timeout and exponential backoff (60 s →
120 s → 300 s) on failures. The applet never talks to vendor APIs directly.

## Security

- API keys and tokens are stored only in KWallet (D-Bus `org.kde.kwalletd6`, folder
  `ai-usage-monitor`) or Secret Service (`secret-tool`), or supplied through configured
  environment variables / existing CLI key files (read-only). The app never writes
  secrets to config, logs, snapshots or diagnostic reports; diagnostics only report
  whether a source exists.
- The monitor is read-only with respect to providers: no purchases, no subscription
  changes, no token refresh/mutation, no model calls.
- No analytics or telemetry is sent anywhere.
- Snapshots omit secrets and are stored locally with user permissions.

## User interface

- **Standalone app** (`aium-app`): Qt Quick Controls “Basic” compact window (~440 px
  wide), system tray icon with tooltip showing selected limits, auto light/dark palette
  following the system colour scheme (with manual override). Views: Usage, provider
  detail, Subscriptions, History, Settings. All labels are translated (EN/PL) via JSON
  catalogues embedded as resources; the default language is English.
- **KDE Plasma 6 applet** (`plasma-applet/package`): KPackage `Plasma/Applet` named
  `io.github.atom66.aiusagemonitor`. `PlasmoidItem` with a compact representation
  (symbolic icon + optional selected limit percentage) and a popup panel with
  non-interactive progress bars, reset countdowns, expandable provider details,
  refresh, configure and pin actions. Colours come from Kirigami theme roles, so light
  and dark Plasma themes are supported automatically, under Wayland and X11. Settings
  use `contents/config/main.xml` + `configGeneral.qml`.
- Progress bars are indicators, not sliders. Colour thresholds (60/80/95 by default)
  and used/remaining mode are configurable. Missing data is shown as “Unavailable”
  with the provider's reason rather than 0%.

## Inspiration from LumiHome

LumiHome established the project shape used here: C++20/Qt 6 static core library,
session D-Bus daemon with a CLI helper, Qt Quick app and a QML-only Plasma 6 KPackage
that reads data through the CLI helper. AI Usage Monitor reuses that layering and
build/test conventions but has no runtime dependency on LumiHome.

## Build and tests

- CMake ≥ 3.21, Ninja, Qt 6.5+ (`Core DBus Gui Network Qml Quick QuickControls2 Sql Svg
  Test Widgets`). GitHub Actions installs Qt 6.8.3 with `jurplel/install-qt-action`
  (Ubuntu 24.04 distro Qt is 6.4 and too old for `QStyleHints::colorScheme`).
- `tests/`: `test_model` (serialization, thresholds, validation), `test_providers`
  (all parsers and explicit-unavailable behaviour), `test_history` (SQLite aggregation,
  forecast, notification dedupe, pruning, export), `test_monitor` (defaults, policies,
  manual subscriptions, budgets, currency totals, backoff, secret redaction, provider
  management). Run with `ctest --test-dir build --output-on-failure`.
