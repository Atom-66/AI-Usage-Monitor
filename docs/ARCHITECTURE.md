# Architecture

AI Usage Monitor is a native Linux application (primary target: KDE Plasma 6) built
with C++20, Qt 6, QML/Qt Quick, D-Bus, SQLite and KWallet/Secret Service integration.

## Components

```
┌──────────────────────────┐      ┌──────────────────────────┐
│ Plasma 6 applet          │      │ Standalone app (tray)    │
│ QML + Plasma Components  │      │ Qt Quick Controls        │
└────────────┬─────────────┘      └────────────┬─────────────┘
             │ aium-ctl applet-json            │ D-Bus (or in-process fallback)
             ▼                                 ▼
┌────────────────────────────────────────────────────────────┐
│ aium-daemon (session D-Bus io.github.atom66.AIUsageMonitor)│
│  Monitor: scheduler, cache, backoff, policies, notifications│
│  ┌──────────────┬───────────────┬───────────────────────┐  │
│  │ Provider reg.│ HistoryStore  │ SecretStore           │  │
│  │ (plugins)    │ (SQLite)      │ (KWallet/Secret Svc)  │  │
│  └──────┬───────┴───────────────┴───────────────────────┘  │
│         │ i18n catalog (EN/PL), URL policy, atomic config   │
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

Shared core modules in `src/core/`:

- `model.*` — snapshots, limits, provider configuration, settings, history stats.
- `monitor.*` — provider registry, scheduling, backoff, caching, D-Bus backing logic.
- `historystore.*` — SQLite history, snapshot cache, notification dedupe table, export.
- `notifications.*` — alert evaluation and freedesktop notification delivery.
- `settings.*` — config load/save, validation, atomic private writes, corrupt backups.
- `secretstore.*` — KWallet/Secret Service/env/key-file secret access.
- `codexauth.*` — shared OAuth locks, Codex token flow/refresh, atomic credential writes.
- `urlpolicy.*` — HTTPS/local-only URL validation and same-origin verification.
- `i18n.*` — embedded EN/PL catalog, limit names and backend message localization.

## Data model (`src/core/model.h`)

- **LimitInfo**: unique id, display name, scope (`subscription`, `api_key`, `budget`,
  `cost`, `balance`), window (`rolling`, `5h`, `daily`, `weekly`, `monthly`, `total`,
  `custom`), unit (`percent`, `usd`, `tokens`, `credits`, `requests`),
  used/remaining/maximum (each with an explicit `has*` flag so missing values are never
  rendered as 0), percent, reset time, note, source and confidence.
- **ProviderSnapshot**: provider identity, account, plan, auth status, connection
  state, error, transient `Retry-After` hint, last sync/last success times, subscription
  info, limits, balance, costs (with `hasCostToday`/`hasCostWeek` flags for
  monthly-only providers), token counters including cache read/creation, models, daily
  series, details, unavailable fields, extras, capabilities.
- **ProviderConfig**: provider id/type/display name, account label, enabled flag, secret
  reference (never the secret itself), options (base URLs, CLI/database paths, key
  files), manual subscription data, hidden limit ids, refresh override, notification
  settings, budgets, low-balance threshold, order.
- **AppSettings**: language (English default, Polish), refresh interval, retention,
  thresholds (defaults 60/80/95%), used/remaining default, panel selection, theme,
  autostart, notifications, exchange rates and provider list. `withDefaults()` normalizes
  out-of-range values and reports warnings; `validate()` strictly rejects invalid values
  for saves and settings updates.

Capabilities tell the UI what a provider can actually report; data that a provider
cannot supply is listed in `unavailable` with a reason.

## Scheduling, cache and reliability

- `Monitor` polls every 5 s tick; each provider has a next-due timestamp.
- Default interval: 300 s; configurable globally and per provider (minimum 30 s).
- Manual refresh honours a 5-second per-provider rate limit and ignores concurrent
  requests for the same provider.
- Failures use exponential backoff `max(30, interval) * 2^(failures-1)`, capped at
  1800 s. Error connections, degraded responses with an error, HTTP 403/429,
  unauthorized/expired/missing-key auth and unconfigured providers count as failures; a
  server `Retry-After` on 429/503 extends the wait when longer. Success resets the
  counter. Changing unrelated settings or another provider's configuration preserves
  the schedule and error count for unchanged providers; changed provider config or
  interval reschedules only that provider.
- Snapshots are cached in SQLite and in `~/.cache/ai-usage-monitor/snapshot.json`; the
  cache is served immediately on startup (and reused for half the refresh interval to
  respect provider limits) and written atomically with owner-only permissions.
- A wall-clock jump > 30 s (suspend/resume) schedules an immediate refresh.
- The Plasma applet does not re-run providers itself: it polls `aium-ctl applet-json`
  (daemon D-Bus with 1.2 s timeout, then cache file only), skips parsing/rebuilding
  UI when the payload is unchanged, runs one request at a time with a watchdog, and
  backs off on failures (60 s → 120 s → 300 s). The countdown refresh timer runs only
  while the popup is expanded.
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

Only genuine daily usage rows are recorded; cumulative model totals (for example
Copilot monthly totals) are never turned into a daily point, and invalid/all-zero rows
are skipped. `historyStats(days)` aggregates daily, per-provider and per-model series
grouped by currency (costs are never summed across currencies), limit history series
and a linear burn-rate forecast for the current reset period (based on the latest
`resets_at` boundary). Ranges start at local midnight. Forecasts are always marked
`estimated: true` and never shown as facts. JSON export is available from the History
view and `aium-ctl export`.

## Notifications

`NotificationEngine` evaluates thresholds (default 80% warning, 95% critical, 100%
exhausted), budget limits, limit resets (detected by a changed `resetsAt` after ≥80%
usage), low balance, upcoming renewal (≤3 days) and loss of authorization. Titles,
bodies and renewal dates are localized EN/PL from the i18n catalog. Events are
candidates with a stable dedupe key; the key is stored in SQLite (and the event marked
sent) only after `NotificationSender` confirms delivery through the freedesktop
notification D-Bus service (`org.freedesktop.Notifications`) via a bounded 2-second
call. Failed deliveries stay retryable, are logged once per event and counted in
diagnostics. Alerts are configurable globally and per provider.

## D-Bus API

Service `io.github.atom66.AIUsageMonitor`, object `/io/github/atom66/AIUsageMonitor`:

- `snapshotJson()` — full UI payload (providers, settings, subscriptions, types,
  localized backend strings)
- `appletJson()` — compact deterministic payload for the Plasma applet (`providers`,
  `settings` with showRemaining/warn/high/critical thresholds, `language`, `lastSync`)
- `refreshAll()`, `refreshProvider(id)`
- `historyJson(days)`, `subscriptionsJson()`, `diagnosticsJson()`
- `setupInfoJson()`, `settingsJson()`, `setSettingsJson(json)`
- `setSecret(id, secret)`, `clearSecret(id)`, `setCodexAuth(id, authJson)`
- `useExistingAuth(id)`, `disconnectProvider(id)`
- `addProvider(type)`, `removeProvider(id)`
- `exportHistory(days, path)`, `quit()`
- signals `snapshotChanged()`, `notification(title, body, key)`

The standalone app uses D-Bus when the daemon is running (all daemon calls are
asynchronous via `QDBusPendingCallWatcher` with explicit result/error signals) and
falls back to an in-process `Monitor` when no daemon is registered or D-Bus is
unavailable. The Plasma applet invokes `aium-ctl applet-json` via Plasma's executable
data engine, which queries the daemon with a short timeout and falls back to the cache
file; it never starts a direct provider refresh. Polling has a single in-flight guard,
a watchdog timeout and exponential backoff (60 s → 120 s → 300 s) on failures. The
applet never talks to vendor APIs directly.

## Security

- API keys, OAuth token sets and remote Hermes tokens are stored only in KWallet
  (D-Bus `org.kde.kwalletd6`/`org.kde.kwalletd5`, folder `ai-usage-monitor`) or Secret
  Service (`secret-tool`), or supplied through configured environment variables /
  existing CLI key files (read-only). The app never writes secrets to config, logs,
  snapshots or diagnostic reports; diagnostics only report whether a source exists.
  Secret removal checks the backend result and propagates failures to the UI/snapshot.
- OAuth refresh (Codex, Claude Code, OpenCode Go) uses official token endpoints under
  an inter-process lock (`auth.lock`/`codex-auth.lock` for Codex,
  `.credentials.json.lock` for Claude Code, `opencode-auth.lock` for OpenCode Go),
  re-reads credentials inside the lock, preserves unknown fields and writes atomically
  with 0600 permissions (0700 directories). Remote Hermes token sets are stored only in
  KWallet/Secret Service. Existing CLI refresh tokens are rotated in place and never
  copied into a second store; failed refreshes leave existing credentials untouched.
- `urlpolicy.*` enforces HTTPS for service/API/OAuth URLs, allows plain HTTP only for
  localhost/loopback/private LAN/ULA/link-local hosts, rejects other schemes, missing
  hosts and embedded userinfo, and requires server-provided verification URLs to share
  the configured console origin.
- Configuration (`config.json`) is validated and written atomically with private
  permissions. A corrupt/unreadable config is preserved as
  `config.json.corrupt-<timestamp>` (0600) and defaults load with a diagnostic warning;
  the original is left untouched if the backup cannot be written.
- The monitor is read-only with respect to provider data: no purchases, no subscription
  changes, no model calls for monitoring, no telemetry sent anywhere.

## User interface

- **Standalone app** (`aium-app`): Qt Quick Controls “Basic” compact window (~440 px
  wide), system tray icon with localized menu, tooltip and notifications, auto
  light/dark palette following the system colour scheme (with manual override). Views:
  Usage, provider detail, Subscriptions, History, Settings (Integrations/General/
  Diagnostics/About), first-run wizard. All user-visible text comes from
  `i18n/en.json` + `i18n/pl.json` embedded as a core resource via `src/core/i18n.*` and
  is checked by `tests/check_i18n.py`. Settings/Wizard validate input before saving and
  show real save/secret/test results; History shows loading/error/empty states,
  per-currency costs and a token-scaled scrollable chart; Subscriptions uses shared
  calendar-date validation.
- **KDE Plasma 6 applet** (`plasma-applet/package`): KPackage `Plasma/Applet` named
  `io.github.atom66.aiusagemonitor`. `PlasmoidItem` with a compact representation
  (symbolic icon + optional selected limit percentage/remaining label) and a popup panel
  with non-interactive progress bars, reset countdowns, expandable provider details,
  refresh, configure and pin actions. The panel, tooltip and popup honour the
  used/remaining mode; language and limit names follow the app payload (generated
  `limitnames.js`), and dates use local time (`timeformat.js`, `appletutil.js`).
  Colours come from Kirigami theme roles, so light and dark Plasma themes are supported
  automatically, under Wayland and X11. Settings use `contents/config/main.xml` +
  `configGeneral.qml`.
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
  Test Widgets`). GitHub Actions installs Qt 6.8 with `jurplel/install-qt-action`
  (Ubuntu 24.04 distro Qt is 6.4 and too old for `QStyleHints::colorScheme`).
- `tests/`: `test_model` (serialization, thresholds, validation, atomic config/cache
  writes), `test_providers` (all parsers, OAuth locks, URL policy, explicit-unavailable
  behaviour), `test_history` (SQLite aggregation by currency, local ranges, forecasts,
  notification delivery confirmation), `test_monitor` (defaults, policies, schedules,
  backoff, secret redaction, applet payload, read-only mode), `test_codexauth` (locks,
  atomic writes, PKCE/refresh), `test_httpclient` (local mock HTTP server: status/error
  mapping, Retry-After seconds/dates with injected clock, timeout, POST bodies),
  `test_localtime` (local/calendar dates, limit names, applet helpers), `test_loginflow`
  (async D-Bus UI, QML harness, tray, browser flows); plus explicit timezone CTest
  variants (`test_history_tz_{warsaw,new_york}`, `test_providers_tz_{warsaw,new_york}`)
  and Python checks `test_applet_qml`, `test_i18n`, `test_versions`, `test_packaging`,
  `test_ctl`.
  Run with `ctest --test-dir build --output-on-failure`.
