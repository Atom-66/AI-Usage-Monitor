# Changelog

All notable changes to AI Usage Monitor are documented in this file.

## 0.5.21 — 2027-01-02

### Fixed
- **`Retry-After` HTTP-dates ending in `GMT` are parsed.** Standard HTTP-date values (IMF-fixdate, e.g. `Sun, 10 Jan 2027 12:05:00 GMT`) were rejected by Qt's RFC 2822 parser, so a server asking clients to back off via a date received no backoff; `HttpClient::parseRetryAfterSeconds()` rewrites the `GMT`/`UTC` suffix to `+0000` and keeps the 24 h cap.

### Added
- **Deterministic `HttpClient` tests** (`tests/test_httpclient.cpp`, ctest `test_httpclient`): local `QTcpServer` mock covers 200 JSON + headers, 429/503/404 status mapping with `Retry-After`, injected-clock parsing of numeric/date/relative values (fixed `now`, no wall clock), timeout and connection-refused errors, and `postJson`/`postForm` request bodies/content types.
- **Regression gaps closed:** `test_monitor::notificationSenderWithoutDaemonKeepsRetryable` (real sender failure on a missing notification daemon leaves dedupe empty and retries), `test_monitor::secretStoreRemoveClearsMemoryCache` (clearing a secret also drops the in-memory copy), `test_history::monthlyResetProducesForecastFromCurrentPeriodOnly` (monthly forecasts, previous-period samples ignored, projections past the reset boundary dropped), `test_loginflow::usageEmptyStateAndProviderFiltering` (UsageView empty state, unconfigured providers hidden, used/remaining caption), `test_ctl.py` section 10 (read-only direct `diagnose`/`history`/`settings`/`setup-info`/`providers`, `export --direct` target-only writes, unwritable export exit 1).
- **Timezone/date matrix in CTest:** `test_history_tz_warsaw`, `test_history_tz_new_york`, `test_providers_tz_warsaw`, `test_providers_tz_new_york` run the boundary-sensitive tests under explicit `TZ=Europe/Warsaw` and `TZ=America/New_York`. Full suite verified at 2027-01-01 and 2027-01-10 (injected clock) in both zones; existing countdown/forecast tests use relative offsets only.
- `docs/ARCHITECTURE.md` test list updated with `test_httpclient`, the timezone variants and `test_packaging`.

## 0.5.20 — 2027-01-02

### Fixed
- **Release workflow no longer overwrites published releases.** The release job now runs `scripts/publish-release.sh`, which never passes `--clobber`: when a release for the tag already exists with published assets (or is already published without assets) it exits with an error, so earlier `SHA256SUMS`/signature artifacts are never replaced; a fix ships as the next SemVer tag. New releases are created with `--verify-tag`, so the workflow never creates tags implicitly. Both tag pushes and manual `workflow_dispatch` runs first verify that the tag exists and points at the checked-out commit, and an early `--check` guard fails before building when the release is already published.
- **Arch PKGBUILD pins a real SHA-256 and only claims x86_64.** `packaging/arch/PKGBUILD` no longer uses `sha256sums=('SKIP')`; it references the deterministic release source tarball (`ai-usage-monitor-<version>-src.tar`, built from the git tree with fixed metadata by `scripts/make-source-tarball.py`, PKGBUILD excluded via `.gitattributes export-ignore`) and stores its exact 64-hex SHA-256, refreshed with `scripts/update-pkgbuild-checksum.sh`. The release workflow generates the tarball, verifies its hash against the PKGBUILD, publishes it as an asset (covered by the signed `SHA256SUMS`), and builds the Arch package with `makepkg` verifying the checksum instead of `--skipinteg`. `arch` now lists only `x86_64`, matching the packages actually published; `aarch64` was never built.
- **`scripts/build-packages.sh` builds every available format and reports missing tools.** It builds DEB (needs `dpkg-deb`), RPM (`rpmbuild`), TGZ and the Arch package (`makepkg` + `git`, verifying the PKGBUILD checksum) whenever their tools are installed, prints an explicit `[skip]` reason plus an install hint for each missing tool instead of silently skipping RPM, and supports `--dry-run` (report only), `--skip-tests` and `--strict` (fail when a format is skipped). README/INSTALL document the source tarball asset and the build script behaviour.

### Added
- `tests/test_packaging.py` (registered as ctest `test_packaging`) checks that `release.yml`/`publish-release.sh` contain no `--clobber`/`--skipinteg` and guard existing releases, simulates the publish flow with a fake `gh` (absent release, empty draft, published release, draft with assets, `--check`), exercises `build-packages.sh --dry-run`/`--strict` with fake tool sets, and verifies source tarball reproducibility, PKGBUILD exclusion and PKGBUILD/SHA-256 equality when the tree is clean.
- `tests/check_versions.py` rejects `sha256sums=('SKIP')`, non-pinned checksums, non-x86_64 `arch` and a PKGBUILD source that does not point at the release source tarball (with self-test fixtures).

## 0.5.19 — 2027-01-02

### Fixed
- **Tray menu and tooltip follow the application language.** `AppController` builds the tray menu actions through the shared core i18n catalog (`trayOpen`, `trayRefreshAll`, `trayQuit`) and retranslates them when the language changes; the tray tooltip uses the localized app title and translates limit names, so `language="pl"` shows Polish labels and `language="en"` shows English ones.
- **User-visible backend messages are localized.** New core module `src/core/i18n.{h,cpp}` provides `translationText()`, `localizeLimitName()`, `localizeMessage()` and `localizeSnapshotPayload()`. Snapshot, applet payload and diagnostics payload translate provider `error`, `source`, `details`, `unavailable`, subscription/limit `note`, `conversionNote`, provider type descriptions/auth hints and limit names using the `msg*` catalog in `i18n/{en,pl}.json` (templates with `%1..%N`), while raw identifiers and on-disk values stay untouched and English output remains byte-identical.
- **Notifications translate limit names.** `NotificationEngine` resolves `limitDisplayName()` through `localizeLimitName()` so Polish notifications contain e.g. “Limit tygodniowy” instead of the English name.
- **Shared limit-name mechanism for app and applet.** `scripts/gen_applet_limitnames.py` now generates both `plasma-applet/package/contents/ui/limitnames.js` (Polish map) and `src/app/qml/limitnames.js` (key map used by `helpers.js`), covering `Hourly limit`, `Session limit`, `Additional limit` and dynamic Antigravity composite names (`<group> — <window limit>`), with the generator verified by `check_i18n.py`.
- **Hardcoded QML text fixed.** `HistoryView` chart maximum label uses the new `chartMaxPrefix` key instead of the hardcoded `"max "` prefix.

### Added
- `tests/check_i18n.py` now scans translation call sites for missing keys, flags unused keys (with documented dynamic families: `msg*`, `limit*`, `src_*`), validates backend message templates/placeholders, verifies both generated limit-name maps, forbids new hardcoded user-visible strings in QML, and includes a self-test proving that a deliberately missing key, unused key, broken template or hardcoded QML string makes the check fail.
- Tests: `test_monitor::localizedTrayNotificationsAndBackendMessages` covers EN/PL tray labels, backend message templates, payload localization, limit names (including composite names) and localized notification bodies; `test_loginflow::trayMenuAndTooltipFollowLanguage` verifies the real tray menu/tooltip in PL and live switching to EN; `test_localtime` covers the new generated limit names.

## 0.5.18 — 2027-01-02

### Fixed
- **Plasma applet panel and tooltip respect the "remaining" mode.** `panelLimit()` now derives the displayed percent from the same used/remaining setting as the popup: the compact panel shows the mode-aware percent (used or remaining), the tooltip includes a readable suffix (`28% remaining` / `28% pozostało`), and the color still follows the used percent thresholds so severity never flips. Shared helper `plasma-applet/package/contents/ui/appletutil.js` (`panelPercent`, `panelLabel`, `displayPercent`, `effectiveLanguage`) keeps panel, tooltip and popup consistent.
- **Applet language follows the application setting.** `Monitor::appletPayload()` includes a `language` field from `AppSettings`; the applet reads it from the payload and uses `effectiveLanguage()` with `Qt.locale()` only as a fallback, so a PL app gives a PL applet even on an EN desktop (and vice versa).
- **Limit name translations come from i18n.** Limit names moved into `i18n/{en,pl}.json` (`limit*` keys); `helpers.js` resolves them via `limitNameKeys`, and the applet map `limitnames.js` is generated from the same i18n source by `scripts/gen_applet_limitnames.py` (verified by `check_i18n.py`). No duplicated translation maps.
- **Subscription renewal date uses the local calendar date.** `subscriptionLine()` formats `renewsAt` through `TimeFormat.formatLocalDate()` instead of slicing the UTC string, so midnight-crossing timestamps display the correct local day.

### Added
- Tests: `test_monitor::appletPayloadIsMinimalAndDeterministic` asserts the payload language (en default, pl after settings update) and stays minimal/deterministic; `test_localtime::appletPanelPercentFollowsRemainingModeAndLanguage` and `test_localtime::appletRenewalDateUsesLocalCalendarDate` (TZ Europe/Warsaw) exercise panel percent/label/language fallback and local date formatting; `check_applet.py` covers panelPercent/label wiring, payload language usage and local renewal dates; `check_i18n.py` validates the generated limit-name map.

## 0.5.17 — 2027-01-02

### Fixed
- **Manual subscription dates no longer shift by timezone.** Shared `subscriptions.js` accepts strict `YYYY-MM-DD` calendar dates, validates real calendar days and stores them as noon UTC (`...T12:00:00Z`) instead of midnight UTC; `helpers.formatDate` renders the stored UTC calendar day and renewal notifications format the date in UTC, so `2027-01-15` reads as the same day in Warsaw, New York and every other zone.
- **Invalid manual subscription data is rejected with field errors.** Empty names, non-numeric or negative prices, invalid currencies, malformed/impossible dates and expiry earlier than renewal are rejected before any save in `SubscriptionsView`, `SettingsView` (advanced manual editor) and `WizardView` (subscription step); each editor shows a localized error at the offending field (Settings also keeps the status message and an inline manual error) and never writes partial data.
- **One shared validation/date implementation.** `src/app/qml/subscriptions.js` is the single source for manual subscription validation, date normalization and form round-tripping used by all three editors; `SettingsView` links to the canonical Subscriptions tab with a shared-logic hint, so the two editors can no longer diverge.
- **Provider selection stays in sync.** `SubscriptionsView` tracks the selected provider by id, refreshes the ComboBox index when the provider list changes (including provider removal and reordering), re-loads the selected provider's data when settings/snapshot arrive while the form is untouched and never clobbers mid-edit input.
- Backend `parseIso` accepts date-only `YYYY-MM-DD` as a noon UTC calendar date and `AppSettings::validate` round-trips the normalized manual subscription unchanged.

### Added
- Tests: `test_localtime::subscriptionDatesValidateAndKeepCalendarDay` (JS validation of dates/prices/names/order/currency, noon UTC storage, reload round-trip, timezone-independent formatting), `test_model::manualSubscriptionCalendarDatesValidateAndRoundTrip`, `test_loginflow::subscriptionsEditorValidationAndProviderSync` and `test_loginflow::settingsManualSubscriptionSharesDateLogic` (inline errors, blocked saves, noon UTC payload, reload, provider-list sync, shared-logic link).

## 0.5.16 — 2027-01-02

### Fixed
- **History chart scale uses tokens only.** `HistoryView` builds one bar per local day and computes the maximum from tokens only; costs never enter the chart scale, so a high-cost/low-token day can no longer shrink or hide the token bars. The chart header shows the real token maximum and bar heights are proportional to it.
- **History refreshes automatically.** The view reloads when a new snapshot arrives while the History tab is active, when the tab becomes visible again in the stack, when the window is re-activated (new `reloadKey`) and on day-range changes; inactive tabs ignore snapshot/reload signals.
- **Empty state instead of zero tiles.** With no usage/cost history the totals tiles and chart are hidden and a localized card explains that history appears after the monitor stores its first snapshot, with a hint to keep the daemon running or refresh providers.
- **Costs are never mixed across currencies.** The total cost card lists one line per currency (sorted, each with its code), provider/model rows use the row's `currency`, and the default USD label is only used when the summary is empty.
- **90-day charts and long names stay readable.** More than 31 daily points use a fixed-slot horizontally scrollable chart with an always-visible scrollbar and every 2nd/5th day labelled; narrow widths thin even monthly labels (every 2nd day at <13 px per slot). Provider/model names and costs elide instead of overflowing, and limit rows keep right-aligned progress bars/percentages.
- Added `AIUM_STARTUP_HISTORY_DAYS` debug/screenshot hook (7/30/90 initial range) wired through `AppController`/`Main.qml`.

### Added
- QML harness regression test `test_loginflow::historyRefreshEmptyStateCurrenciesAndChartScale` covering the empty state, 90-day multi-currency fixture with cost > tokens/1000 (max 2000 tokens, 66 px full bar vs 3.3 px small bar), per-currency totals (USD/EUR never summed), 18 visible day labels for 90 days, scrollable plot width, elided long names, snapshot/reloadKey/active refresh behaviour and error handling.

## 0.5.15 — 2027-01-02

### Fixed
- **Visible countdowns refresh every 30 s without new network requests.** The main window timer now bumps a shared `countdownTick` that is passed through `UsageView`/`ProviderRow` and `ProviderDetail`, and every "Resets in"/"Renews/expires in" label (`H.countdown(..., countdownTick)`) depends on it, so countdowns stay accurate between snapshots instead of freezing until the next poll.
- **Malformed snapshot/translation JSON no longer breaks the UI.** `reloadSnapshot()` and `reloadStrings()` parse inside try/catch and validate object types; a corrupt snapshot keeps the previous snapshot/settings visible and shows a localized `snapshotInvalid` error in the footer (EN/PL) instead of throwing, invalid provider types are ignored, invalid translations keep the previous language table, and the next valid snapshot clears the error.
- **Footer status colors follow the message kind.** New `statusIsError`/`statusIsProgress` flags and `setStatus()` replace the old check that only treated the browser-login success text as green. Success messages (`keyStored`, `settingsSaved`, `existingAuthUsed`, `keyCleared`, `hermesLoginSuccess`, successful connection test) render green, errors render red, and in-progress messages (`savingSettings`, `savingKey`, `waitingAuth`) render muted.

### Added
- QML harness regression tests (`test_loginflow`): the countdown timer advances the shared tick without re-reading or changing the snapshot, `ProviderRow` and `ProviderDetail` countdown labels update when the tick changes and stay unchanged without it, malformed snapshot/provider-types/translation JSON keeps previous data and shows the localized error without exceptions, and status label colors match success/error/progress messages.

## 0.5.14 — 2027-01-02

### Fixed
- **Settings and Wizard report the real result of saves and secret storage.** `saveGeneral`/`doSave`/`doSaveAndTest` in `SettingsView` and `connectWithKey`/`connectHermes` in `WizardView` wait for `settingsSaveFinished`/`secretOperationFinished` signals and show the actual success or error in the local status message; a secret-storage failure (for example missing KWallet/Secret Service) is shown in red in place of the provider status and is never overwritten by "Testing connection…" or "Connection test started…", and the connection test is skipped. `WizardView` finish/skip also wait for the save result and display save errors in the footer. Local `setSecret` errors now carry the underlying storage reason instead of a generic "failed".
- **Settings and Wizard validate input before saving.** Invalid thresholds (`0 < yellow < orange < red ≤ 100`), refresh intervals, retention days, budgets, low-balance thresholds, notification percentages and ordering, manual subscription price/currency/dates (including expiry before renewal), exchange-rate entries, provider name and required API keys/Hermes URL show localized error messages and are not sent to the backend; the backend `AppSettings::validate` now also rejects invalid per-provider notification percentages and manual subscription price/currency/date ranges.
- **Diagnostics states and refresh.** Entering the Diagnostics tab or changing the snapshot refreshes diagnostics asynchronously; `BusyIndicator` and loading label render while waiting, data errors appear in red, and empty responses show an explicit "No diagnostics data available" state.
- **Theme follows asynchronously loaded snapshot.** `AppController` emits `themeChanged` when a daemon/local snapshot arrives, so dark/light themes load correctly after a delayed daemon connection.
- **Local fallback initialization is deferred off the constructor.** When no daemon is registered, the in-process monitor is initialized on the next event-loop turn instead of inside the `AppController` constructor, so window creation never blocks on config/SQLite/cache disk work.

### Added
- QML harness regression tests in `tests/test_loginflow.cpp`: invalid threshold/amount/date/exchange-rate input is rejected with visible UI messages, valid values save through the controller, save errors replace the fake success, secret storage failure is shown and not overwritten while blocking the test, diagnostics loading spinner/data/error/empty states refresh on entry and snapshot change, Wizard rejects empty keys and shows secret/storage and Hermes URL errors, and `test_model` covers provider notification/manual subscription validation.

## 0.5.13 — 2027-01-02

### Fixed
- **The app window no longer freezes on a slow, busy or unreachable daemon.** `AppController` now performs all daemon D-Bus calls asynchronously with `QDBusPendingCallWatcher` instead of blocking the GUI thread with `QDBus::Block` (previously up to 8 seconds for `exportHistory`, 3–4 seconds for `history`/`diagnostics`/`saveSettings`/`setSecret`, 2.5 seconds in the constructor). Every QML-facing operation (`history`, `diagnostics`, `exportHistory`, `saveSettings`, `setSecret`, `clearSecret`, `refreshProvider`, `addProvider`, `removeProvider`, `useExistingAuth`, `disconnectProvider`, `refreshSetupInfo`, `reload`) returns immediately and delivers its result or error through dedicated Qt signals.
- **Startup does not wait for the daemon.** `connectToBackend` probes the daemon asynchronously with a short timeout (1.2 s) and falls back to the in-process monitor explicitly when the service is not registered; the window appears immediately even when a mock daemon sleeps for seconds. QML bridges (login flows, settings saves and provider actions) follow the same asynchronous pattern.
- **QML shows loading and error states.** History shows a busy indicator and load error, diagnostics shows a spinner and error instead of silently rendering `{}`, JSON export shows an exporting state and failure message, and settings/key operations show saving/testing states with error feedback. Daemon failures are surfaced via signals rather than silently returning empty or `{}`; `diagnostics()` no longer creates a temporary writable `Monitor` and never writes config in a fallback.

### Added
- Regression tests in `tests/test_loginflow.cpp` with a private session bus and a slow mock D-Bus daemon (`tests/slow_daemon.cpp`): every Q_INVOKABLE returns in under 150 ms while the daemon sleeps 250 ms per call, results arrive via signals, startup stays under 200 ms, unavailable daemon uses the local backend without blocking, and daemon errors are emitted explicitly instead of an empty `{}` fallback.

## 0.5.12 — 2027-01-02

### Fixed
- **`aium-ctl snapshot --direct` is read-only.** The CLI runs `Monitor` in read-only mode: it no longer creates config or history databases, records `limit_history`/`daily_usage`, writes the snapshot cache or notification dedupe, or sends notifications; an existing history database is opened read-only. The direct fallback of `snapshot` and direct `diagnose`/`history`/`settings get`/`providers`/`setup-info` use the same read-only mode.
- **`aium-ctl refresh --direct <providerId>` refreshes only the selected provider** and fails with an error for an unknown or disabled id (validated read-only before any file or network work). Without an id it still refreshes all enabled providers; the daemon-backed `refresh <id>` also reports provider errors with a non-zero exit status.
- **`--json` has one uniform meaning.** `--json` prints compact single-line JSON and the default prints indented JSON for every JSON-producing command, regardless of whether the payload came from the daemon, the cache file or a direct fetch.
- **Argument validation and exit codes.** Unknown options, options not valid for the command, unexpected arguments, invalid `days` (integer 1-3650), invalid provider ids and unknown `settings` subcommands exit with status 2 plus a message; runtime failures and direct-fetch timeouts exit with status 1 instead of printing a partial snapshot with status 0. `AIUM_DIRECT_TIMEOUT_MS` overrides the direct fetch timeout for tests.

### Added
- Regression tests: `tests/test_ctl.py` covers read-only `snapshot --direct` (no config/history/cache/notification writes and no notification attempt), direct timeout failure, per-provider `refresh --direct`, JSON format consistency and usage-error exit codes; `test_monitor::readOnlyModeDoesNotMutateState` checks the Monitor read-only contract against fresh and pre-existing history/cache.

## 0.5.11 — 2027-01-02

### Security
- **OpenCode Go sign-in and token refresh no longer send credentials over insecure transports.** A shared URL policy (`src/core/urlpolicy.*`) allows `https://` for any host and `http://` only for localhost, loopback, private LAN ranges and IPv6 loopback/ULA/link-local addresses; other schemes and URLs with embedded userinfo are rejected. It is enforced by `AppController::startBrowserLogin` before any device-code request or browser launch, by `providerConsoleUrl`/`setProviderBaseUrl` (config and `AIUM_OPENCODE_CONSOLE_URL`), and by `OpenCodeGoProvider::fetch`/`refreshAndRetry` for both `consoleUrl` and `baseUrl` (invalid endpoints fail with an error snapshot and issue no requests).
- **Verification URLs stay on the configured console origin.** The server-supplied `verification_uri`/`verification_uri_complete`, after resolving relative paths against `consoleUrl`, must match the console scheme, host and effective port and pass the same https/localhost policy; foreign hosts and http downgrades are rejected without opening the browser. The Hermes sign-in URL check now uses the same shared policy.
- Provider errors and details never include access or refresh tokens.

### Added
- Regression tests: URL policy matrix (https, localhost/private LAN http, rejected public http/userinfo/other schemes), OpenCode refresh/base-url rejection with zero HTTP requests and no token leaks, insecure console rejection in the login flow, and foreign `verification_uri` rejection.

## 0.5.10 — 2027-01-02

### Fixed
- **Copilot monthly-only costs are no longer shown as $0.00 per day/week.** Snapshots carry `hasCostToday`/`hasCostWeek`; when the provider only reports monthly billing, `costToday`/`costWeek` are serialized as `null` and the app detail view and Plasma applet render `—` (or only "this month") instead of a fake zero. `costMonth`, credits and models are preserved.
- **OpenRouter surfaces every parse error.** A malformed `/key` response is now reported in `unavailable` even when `/credits` already returned HTTP 403/404, so a broken payload is never hidden behind the expected management-key permission message.
- **OpenAI and Anthropic cost parsers never sum mixed currencies.** Results are accumulated and grouped per currency; scalar today/week/month totals come from the dominant currency only, daily points keep one row per currency, and a mixed-currency warning is added to `unavailable`. Cost buckets are attributed to their UTC calendar date (matching the API's UTC day buckets) instead of shifting to a local date.
- **Naive ISO timestamps are converted from local time to UTC.** `parseIso` rebuilds offset-less timestamps in the system time zone before converting to UTC (previously local components were reinterpreted as UTC), matching explicit-offset timestamps which are also normalized to UTC.

### Added
- Regression tests in `test_providers`: Copilot snapshot flags/serialization round-trip, OpenRouter 403 `/credits` + malformed `/key`, OpenAI/Anthropic mixed-currency grouping, UTC bucket dates at midnight, and naive ISO parsing in child processes under `TZ=Europe/Warsaw` and `TZ=America/New_York`.

## 0.5.9 — 2027-01-02

### Fixed
- **Hermes active Kanban tasks are counted across all current board databases.** `HermesProvider::readLocalStats` sums `running`/`in_progress` tasks from the legacy `~/.hermes/kanban.db` and every `~/.hermes/kanban/boards/*/kanban.db`, opening each read-only and skipping missing or damaged databases; task titles and bodies are never exposed.
- **Hermes daily costs prefer recorded actual cost.** Daily buckets from `sessions` sum `actual_cost_usd` when greater than zero and fall back to `estimated_cost_usd` otherwise (matching the per-model total logic), so today/week/month costs are no longer understated; older schemas without the column still fall back to estimates.
- **Hermes setup detection respects the configured database path.** `Detection::detectAll` accepts a Hermes DB path override and `Monitor::setupInfo` passes the `dbPath` from Hermes provider configuration, so setup-info and the wizard report `localDbFound=true` for a working custom database.

### Added
- Regression tests: temporary SQLite databases covering legacy + two board Kanban databases with active tasks, corrupt board DB skipped, actual-cost daily totals with estimate fallback, snapshot does not leak task titles, and custom Hermes `dbPath` detection and `setupInfo`.

# Changelog

All notable changes to AI Usage Monitor are documented in this file.

## 0.5.9 — 2027-01-02

### Fixed
- **Claude Code local logs no longer re-scan every file on each poll.** `readClaudeProjects` keeps an incremental per-file cache (`<dataDir>/cache/claude-local-cache.json`: path, mtime, size, birth time, byte offset and parsed records) and only parses newly appended complete lines; unchanged files are reused without being opened. Cache writes are skipped when nothing changed.
- **Claude Code token accounting is correct.** Usage entries are deduplicated by `message.id` (falling back to `uuid`), globally across project logs, so repeated streaming entries no longer double tokens or requests; `cache_creation_input_tokens` is counted and exposed as `cacheCreationTokens` (including the provider detail cache-write row) and in the local-log details. Daily points are kept per day and model.
- **Codex CLI session logs are dated by event time.** Cumulative `token_count` totals are converted to per-event deltas and attributed to the local day of the event's `timestamp` (file mtime only as fallback), so a session spanning midnight is split across the right days; `requests` counts token-count events instead of `daily.size()`. The same incremental mtime/size/offset cache (`codex-local-cache.json`) skips unchanged files and parses only appended lines.
- **OpenCode Go and Hermes local SQLite statistics are cached.** The heavy `GROUP BY` aggregations are reused while the database signature (size/mtime of the database plus `-wal`/`-shm`) is unchanged, avoiding growing per-poll SQL costs; any database change invalidates the cache. Hermes time-dependent cost buckets, active session count and Kanban active task count are still recomputed cheaply on every poll.

### Added
- Regression tests: duplicate `message.id` across lines and project logs counted once, `cache_creation_input_tokens` included, unchanged logs not re-read (in-place same-size/mtime corruption still returns cached stats) and appended lines parsed incrementally for both Claude and Codex; Codex event-timestamp day attribution and request counts; Hermes and OpenCode SQLite stats cache reuse plus refresh after DB update; 1440-line/12-file fixture poll timing (first poll ~69 ms, cached poll ~8 ms locally).

## 0.5.7 — 2027-01-02

### Fixed
- **History stats no longer sum costs across currencies.** `HistoryStore::historyStats` groups `daily`, `providers` and `models` rows by currency as well as by day/provider/model, emits a `currency` field on every row and never adds USD/EUR/CNY together. `HistoryView` sums and formats each currency separately (a single currency keeps the previous single-amount display), and the daily chart collapses per-currency rows into one bar per local day.
- **History range uses local midnight.** `limit_history` queries start at local midnight (`QTimeZone::systemTimeZone()`), matching the local days used by `daily_usage`, instead of UTC midnight.
- **Forecasts work for weekly/monthly windows and stay within the current period.** Projection points are selected from the current reset period (bounded by the previous distinct reset boundary stored in history, with small rolling drift treated as the same boundary) instead of `resets_at - 8h`; `estimated: true` is preserved.
- **Downsampling keeps the newest sample.** Limit series are reduced to at most 120 points while always retaining the last measurement.

### Added
- Regression tests: mixed-currency rows are not merged; local-midnight range boundary; a weekly reset three days ahead yields a forecast and older-period samples are ignored; downsampling 300 points keeps the last point.

## 0.5.6 — 2027-01-02

### Fixed
- **Clearing a stored key reports failures and updates the UI immediately.** `SecretStore::remove` now handles KWallet 5 (`org.kde.kwalletd5`) as well as KWallet 6 (`org.kde.kwalletd6`) and `secret-tool`, verifies `removeEntry`/`hasEntry`/`secret-tool clear` results and returns an error — never a silent success — when a backend refuses or the entry remains. `Monitor::removeProviderSecret` and `disconnectProvider` propagate that error, and after a successful removal the provider snapshot is refreshed (`authStatus=missing_key`, `connection=not_configured`, `configured=false`, unavailable reason), immediately persisted to the snapshot cache and announced with `snapshotChanged`. The app and daemon return `ERROR: <reason>` to QML, which displays it instead of claiming the key was cleared.
- **OpenCode Go OAuth refresh is serialized across processes.** Refreshing/rotating the token set now takes an advisory `flock` on `<dataDir>/opencode-auth.lock` (removed when the refresh finishes), re-reads the stored token set inside the critical section and reuses a token already rotated by a parallel daemon/app/`aium-ctl` process instead of replaying a stale refresh token. The rotated token is saved to the secret store while the lock is held and verified by reading it back.
- **Hermes refresh write failures are no longer silent.** `HermesProvider::saveTokenSet` returns the secret-store error; when a refreshed token cannot be persisted the snapshot reports `authStatus=unknown`, `connection=error` with the storage error in `error`/`details` instead of continuing with an unsaved session.

### Added
- Regression tests: KWallet 5/6 and `secret-tool` removal (confirmed success, idempotent missing entry, backend failures) using a private test D-Bus service and fake `secret-tool`; two concurrent OpenCode OAuth refreshes perform a single rotation and leave no lock file behind; Hermes refresh save failure propagates to the snapshot; clearing a provider secret immediately updates the snapshot and cache and emits `snapshotChanged`.

## 0.5.5 — 2027-01-02

### Fixed
- **Notification dedupe no longer drops undelivered alerts.** `NotificationEngine::evaluate` now only returns event candidates and never writes the dedupe table; `Monitor` marks a notification as sent via `confirmSent` only after `NotificationSender::send` confirms the freedesktop `Notify` D-Bus call succeeded. `NotificationSender` uses a bounded synchronous call and treats both a missing `org.freedesktop.Notifications` daemon and D-Bus errors as failures, so the same alert is retried on the next evaluation instead of being permanently lost. Repeated failures for one event are logged once until delivery succeeds, and the diagnostics report a `notificationFailures` counter.
- **Localized notification content.** Notification titles and bodies are read from the shared i18n catalogs (`i18n/en.json`, `i18n/pl.json`) according to `AppSettings.language`, including the renewal date format and percent formatting. English remains the fallback for unknown languages or keys.

### Added
- Regression tests: candidate evaluation stays unmarked until `confirmSent`, failed sender retries on later evaluations while success dedupes, and PL/EN notification content (threshold, exhausted, low balance, renewal date format, authorization loss).

## 0.5.4 — 2027-01-02

### Fixed
- **Atomic, private config and cache writes.** `SettingsStore::save`, corrupt-config backups and `Monitor::persistSnapshot` now write through `QSaveFile` with `setDirectWriteFallback(false)`, owner-only `0600` file permissions and `0700` config/cache directories. A failed write leaves the previous config or snapshot untouched instead of removing it first.
- **Corrupt configuration is preserved and reported.** When `config.json` is unreadable, invalid JSON or not a JSON object, `SettingsStore::loadWithInfo` stores the original bytes as `config.json.corrupt-<timestamp>` (0600) and returns defaults with an error; `Monitor::initialize` reports it in diagnostics (`configError`, `configBackup`) rather than overwriting the only copy silently. Defaults are written only after the backup succeeded.

### Added
- **Range validation with explicit feedback.** `AppSettings::withDefaults` now validates `refreshSeconds` (30..86400), `historyRetentionDays` (1..3650), thresholds (`0 < warn < high < critical <= 100`), non-negative exchange rates, budgets and low-balance thresholds, plus per-provider refresh intervals, and returns every normalization as a warning (`configWarnings` in diagnostics). `AppSettings::validate` and `SettingsStore::save` reject out-of-range values instead of silently rewriting them, and `Monitor::updateSettings` returns the validation error to the UI.
- Regression tests for missing config defaults, corrupt JSON backup + diagnostics, private atomic saves (failed write keeps old file), private snapshot cache and validation boundaries.

## 0.5.3 — 2027-01-02

### Fixed
- **Provider backoff now covers degraded errors.** Snapshots with `connection == "degraded"` and a non-empty error (for example Claude/Codex HTTP 403 or 429 rate limits, OpenRouter/API-key permission errors) increment the provider error counter and schedule exponential backoff (2× per failure, 30 s minimum, 1800 s cap) instead of resetting the interval and retrying every few minutes. A real success (`online`, or `degraded` without an error) still resets the counter.
- **Retry-After is honoured.** `HttpClient` parses the `Retry-After` header (seconds or HTTP date) on 429/503 responses; Claude, Codex, OpenRouter and Hermes propagate it with rate-limit snapshots, and `Monitor` uses it for `nextDue` when it asks for a longer wait than the computed backoff (never blocking the UI).
- **Saving unrelated settings no longer resets provider schedules.** `Monitor::reloadProviders` preserves each provider's error count and `nextDue` when its configuration and effective refresh interval are unchanged, so changing the theme, thresholds or exchange rates no longer clears backoff or triggers an immediate network fetch. Changing a provider's own settings still reloads and reschedules it.

### Added
- Regression tests in `tests/test_monitor.cpp`: degraded 403/429 backoff growth and cap, Retry-After override rules, success reset, `backoffSeconds` minimum boundary, and `updateSettings` preserving schedule/error state for unchanged providers while provider config changes still reload.

## 0.5.2 — 2027-01-02

### Fixed
- **History no longer records cumulative per-model totals as today's usage.** `HistoryStore::recordSnapshot` now writes only genuine provider-reported daily series (`snapshot.daily` with a valid date) into `daily_usage`. Providers without a daily series (for example GitHub Copilot, whose billing API only exposes a month-to-date aggregate) previously had their whole month written into today's row on every poll, inflating history and losing days. Monthly usage stays in the snapshot (`models`, `costMonth`).
- **Zero/partial snapshots can no longer wipe history.** All-zero daily rows and rows with an invalid date are skipped, so a failed or partial snapshot never overwrites an existing day's tokens/costs.

### Added
- Regression tests in `tests/test_history.cpp`: cumulative model totals without a daily series write no `daily_usage` row, a Copilot `parseAiCreditUsage` snapshot keeps `hasTokens`/`costMonth` with no daily history, and a real daily point still upserts the same day while all-zero/invalid rows are ignored.

## 0.5.1 — 2027-01-02

### Fixed
- **Deterministic OpenAI and Anthropic cost parser tests.** `OpenAIProvider::parseCosts` and `AnthropicProvider::parseCosts` accept an optional reference date (defaulting to the current date, so production behavior is unchanged). Cost tests use fixed dates and cover day, week and month boundaries plus the month-start regression where a bucket 10 days ago belongs to the previous month and must not be counted in the monthly total.

## 0.5.0 — 2026-12-26

### Added
- **Settings → About tab** (`O programie` in Polish): shows the current app version read from the build (`AIUM_VERSION`, same source as `aium-ctl version`), a short description, daemon connection status, clickable project website and GitHub links, and a Copy version info button for bug reports. No network calls are made when opening the tab.

## 0.4.3 — 2026-12-26

### Fixed
- **Plasma applet polling no longer puts provider work in plasmashell’s polling path.** The applet now requests a compact daemon payload via `aium-ctl applet-json`; the CLI only talks to the daemon over D-Bus with a 1.2 s timeout and otherwise reads the cached snapshot file. It never falls back to a direct provider refresh (network requests, KWallet, SQLite and CLI subprocesses like `agy`) while polling from plasmashell.
- Applet polling now allows only one in-flight request, guards it with a 12 s watchdog timeout, and backs off on failures (60 s → 120 s → 300 s, reset on success). Manual refresh uses `aium-ctl refresh --no-direct` and re-reads the snapshot after the daemon request.
- The applet skips JSON parsing and provider model/UI rebuilds when the payload is unchanged, and the 30 s countdown timer runs only while the popup is expanded; the panel/tooltip bindings no longer re-evaluate on every countdown tick.
- **Daemon:** added `appletJson()` (compact, deterministic payload without `providerTypes`/`subscriptions`), persisted the snapshot cache at daemon start so the applet has cached data immediately, and hardened the user unit with `Nice=5`, `CPUQuota=20%`, `MemoryHigh=192M`, `MemoryMax=256M`, `RestartSec=10` and a 5-restarts/300 s start limit (plus `TimeoutStopSec=5`).
- **CLI:** added `aium-ctl applet-json` and `--no-direct`/`--cached` for `snapshot` and `refresh`; snapshot/applet D-Bus lookups use a 1.2 s timeout.

## 0.4.2 — 2026-12-24

### Fixed
- The Plasma 6 applet header now shows the last sync time in the system’s local timezone (CET/CEST) instead of displaying the UTC hour with a hardcoded “UTC” suffix; the stored/API timestamp remains ISO 8601 UTC with an explicit `Z`.

## 0.4.1 — 2026-12-23

- **New brand icon:** app, tray, Plasma 6 applet, desktop entry and package icons use the new gauge mark (new full-colour icon on a dark tile and a recolourable symbolic variant kept legible at 16, 24 and 32 px).
- **Website branding:** `aiusage.atomcode.pl` uses the new `favicon.svg`, `favicon.ico`, 16/32/48/180/192/512 px PNG icons and the 1200×630 OpenGraph image with `og:image` / `twitter:image` metadata; header, hero and footer use the updated logo.
- **Sharper screenshots:** the six website captures were re-rendered from the running app at 2× HiDPI resolution with synthetic sample data only (no API keys or tokens) and keep their natural aspect ratio without upscaling.
- **Docs:** README screenshot gallery uses the refreshed captures.

## 0.4.0 — 2026-12-22

- **Official one-command Linux installer (`install.sh`, https://aiusage.atomcode.pl/install.sh):** detects the distribution/architecture, downloads the latest stable GitHub Release, verifies the Ed25519-signed `SHA256SUMS` and package SHA-256, then installs the native `.pkg.tar.zst` package via `pacman -U` on Arch/Garuda/CachyOS/EndeavourOS/Manjaro, `.rpm` via `dnf` on Fedora or `.deb` via `apt` on Debian/Ubuntu. Re-running is idempotent and preserves user configuration/history; `--uninstall` keeps user data and `--purge` removes config, history and cache. Legacy unmanaged installs are migrated safely.
- **Release pipeline:** every new stable release now builds and attaches the Arch package and signs `SHA256SUMS` as `SHA256SUMS.sig` (Ed25519); the website shows the installation command with a copy button and readable script link, and README/README.pl/docs document installation, updates, manual packages and uninstall.
- **Website:** installation, compatibility and download sections show the one-command installer, copy button, Arch package and signed checksums while keeping manual `.deb`/`.rpm`/`.tar.gz` downloads.

## 0.3.5 — 2026-12-22

### Fixed
- Plasma 6 applet settings buttons now open the real AI Usage Monitor settings window instead of the Plasma applet configuration dialog. The header settings icon opens Settings → Integrations, each provider’s configure/sign-in icon opens that provider’s configuration directly, and “Add provider” opens the integrations management section. The applet’s native Plasma configuration remains available from the standard KDE context menu.
- `aium-app` is now single-instance: a second launch (for example from the applet) forwards its arguments over a local socket to the running window, which is raised and switched to the requested settings section/provider or setup wizard instead of opening another window. Added `--settings-section`, `--settings-provider` and `--settings-advanced` command-line options (environment variables still work for tests).

## 0.3.4 — 2026-12-22

### Fixed
- Saving/testing an API token is no longer disabled while a browser sign-in is pending: the provider editor keeps “Save and test” usable, and using it cancels the pending browser sign-in for that provider first.

## 0.3.3 — 2026-12-22

### Fixed
- OpenCode Go browser sign-in opened no usable page: the live device endpoint returns a root-relative `verification_uri_complete` (`/console/device?user_code=…&client_id=opencode-cli`), which the app passed straight to the browser. It now resolves relative verification URIs against the console origin and rejects invalid/non-HTTP(S) URLs, and the login-flow test covers the relative form.
- Stuck “Waiting for browser sign-in…” state blocked other actions: browser login can now be cancelled from the provider details and provider editor, starting a sign-in for another provider no longer silently does nothing, and the provider editor’s busy state only applies to the provider currently signing in, so saving/testing an API token is not blocked by an abandoned browser login.

## 0.3.2 — 2026-12-22

### Fixed
- `test_loginflow` no longer talks to an installed AI Usage Monitor daemon when run on a desktop with an active session bus. Previously the test only unset `DBUS_SESSION_BUS_ADDRESS`, but libdbus autolaunch still discovered the real session bus, so the app controller attached to the installed daemon and its own config; the OpenCode device-code request went to the real console instead of the mock server and the Codex callback was rejected by the daemon. The Garuda installer's test step therefore failed on machines where the daemon service was already installed and running.
- `AppController` accepts `AIUM_FORCE_LOCAL=1` to skip session-bus daemon discovery and always use the in-process monitor; login-flow tests now set it and point `DBUS_SESSION_BUS_ADDRESS` at a private nonexistent socket.

## 0.3.1 — 2026-12-22

### Fixed
- ChatGPT/Codex refresh now runs under the shared Codex `auth.lock` with a re-read inside the lock, preserving unknown fields with atomic 0600 writes; a failed refresh no longer modifies the CLI credential file. In-app browser login stores its own session in KWallet/Secret Service and shares an existing Codex CLI session in place without copying rotating refresh tokens or overwriting existing CLI auth.
- HTTP 403/429/5xx, malformed responses and network failures are no longer reported as expired authorization: only permanent OAuth rejection (401/rejected refresh) marks expired. In-app token exchange rejects forged callback state, validates redirect/verifier fields and reports one inline failure message without tokens.
- OpenCode Go prefers the live v2 `opencode.db` credential ahead of stale legacy `auth.json`, supports browser device sign-in with token rotation in KWallet, and no longer mislabels 403/429/5xx as expiry. Claude Code refreshes expired OAuth under a file lock and distinguishes expired OAuth from rejected API keys.
- Added deterministic OAuth/JWT/refresh/locking, mock-provider, browser PKCE callback/state and app-session tests (`test_codexauth`, `test_loginflow`, extended `test_providers`/`test_monitor`), while retaining existing version-consistency checks.

## 0.3.0 — 2026-12-22

### Fixed
- Plasma 6 applet popup: removed the horizontal scrollbar and clipping, made height content-driven and capped to the available screen work area (respecting availableScreenRect), kept header/pin and “Add provider” reachable, enabled vertical wheel/touchpad scrolling through first and last provider, fixed expand/collapse height updates, corrected used/remaining percentage math for non-100 and currency limits, removed duplicated subscription/provider names and balance, and added a compact direct “Sign in again / Configure” action for failed or unauthorized providers. Row width, spacing and alignment now follow the popup width and scale. Verified in a rootless Plasma 6 plasmoidviewer/plasmawindowed runtime across widths, scales, themes, languages and 0–8 providers.
- Settings layout: provider list and selected-provider form are independent scroll areas; ScrollViews bind contentHeight to inner content, disable horizontal scrolling, and support mouse wheel, touchpad and keyboard (PageUp/PageDown, Ctrl+Up/Down); expanded Advanced options, Diagnostics raw JSON and footer actions are fully reachable without clipping at narrow sizes and on resize.
- Provider details, Subscriptions, History and Setup Wizard use the same content-driven ScrollView pattern; long provider lists adapt their row budget to window height; headers/tabs/buttons wrap or elide without horizontal overflow.
- Authorization: OpenCode Go reuses active credentials from `~/.local/share/opencode/auth.json` or the active `credential` row in `~/.local/share/opencode/opencode.db` (including `opencode-go` and `opencode` integration ids), stores OAuth tokens through the secret backend, refreshes them automatically, and supports an in-app device-code browser login that polls safely and opens the system default browser. Codex reads `~/.codex/auth.json`, refreshes expired access tokens via the OAuth token endpoint while preserving unknown fields and 0600 permissions, shows a clear re-login banner when expired, and supports PKCE browser login with a loopback callback (state/CSRF validation) writing the CLI-compatible auth file. Login failures surface one inline message instead of duplicates. Existing CLI sessions are never modified during detection; only explicit user login/refresh writes tokens.
- Limit presentation: one bar per independent limit with used/remaining toggle, remaining amount, reset countdown, renewal date, balance/credits, and no fake 0% for unavailable data. Usage-only limits (for example Copilot AI credits) are labelled “Used: …” without a misleading cap, local CLI token statistics are collapsed under a separate “Local CLI statistics” section with an explicit disclaimer, and duplicate provider/subscription names are removed.
- Polish localization: clearer “Widok: wykorzystane/pozostałe limity”, day pluralization in countdowns, and consistent limit/reset wording.
- Update lifecycle: `install-garuda.sh` removes stale applet package files before install, verifies installed `aium-ctl`, applet metadata and running daemon versions, restarts the user service, clears the Plasma QML cache and restarts plasma-plasmashell when active. Added `tests/check_versions.py` to enforce CMake, applet metadata, Arch/Fedora packaging, CHANGELOG and website version consistency.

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
## 0.5.9 — 2027-01-02

### Fixed
- **Claude Code local logs no longer re-scan every file on each poll.** `readClaudeProjects` keeps an incremental per-file cache (`<dataDir>/cache/claude-local-cache.json`: path, mtime, size, birth time, byte offset and parsed records) and only parses newly appended complete lines; unchanged files are reused without being opened. Cache writes are skipped when nothing changed.
- **Claude Code token accounting is correct.** Usage entries are deduplicated by `message.id` (falling back to `uuid`), globally across project logs, so repeated streaming entries no longer double tokens or requests; `cache_creation_input_tokens` is counted and exposed as `cacheCreationTokens` (including the provider detail cache-write row) and in the local-log details. Daily points are kept per day and model.
- **Codex CLI session logs are dated by event time.** Cumulative `token_count` totals are converted to per-event deltas and attributed to the local day of the event's `timestamp` (file mtime only as fallback), so a session spanning midnight is split across the right days; `requests` counts token-count events instead of `daily.size()`. The same incremental mtime/size/offset cache (`codex-local-cache.json`) skips unchanged files and parses only appended lines.
- **OpenCode Go and Hermes local SQLite statistics are cached.** The heavy `GROUP BY` aggregations are reused while the database signature (size/mtime of the database plus `-wal`/`-shm`) is unchanged, avoiding growing per-poll SQL costs; any database change invalidates the cache. Hermes time-dependent cost buckets, active session count and Kanban active task count are still recomputed cheaply on every poll.

### Added
- Regression tests: duplicate `message.id` across lines and project logs counted once, `cache_creation_input_tokens` included, unchanged logs not re-read (in-place same-size/mtime corruption still returns cached stats) and appended lines parsed incrementally for both Claude and Codex; Codex event-timestamp day attribution and request counts; Hermes and OpenCode SQLite stats cache reuse plus refresh after DB update; 1440-line/12-file fixture poll timing (first poll ~69 ms, cached poll ~8 ms locally).

## 0.5.7 — 2027-01-02

### Fixed
- **History stats no longer sum costs across currencies.** `HistoryStore::historyStats` groups `daily`, `providers` and `models` rows by currency as well as by day/provider/model, emits a `currency` field on every row and never adds USD/EUR/CNY together. `HistoryView` sums and formats each currency separately (a single currency keeps the previous single-amount display), and the daily chart collapses per-currency rows into one bar per local day.
- **History range uses local midnight.** `limit_history` queries start at local midnight (`QTimeZone::systemTimeZone()`), matching the local days used by `daily_usage`, instead of UTC midnight.
- **Forecasts work for weekly/monthly windows and stay within the current period.** Projection points are selected from the current reset period (bounded by the previous distinct reset boundary stored in history, with small rolling drift treated as the same boundary) instead of `resets_at - 8h`; `estimated: true` is preserved.
- **Downsampling keeps the newest sample.** Limit series are reduced to at most 120 points while always retaining the last measurement.

### Added
- Regression tests: mixed-currency rows are not merged; local-midnight range boundary; a weekly reset three days ahead yields a forecast and older-period samples are ignored; downsampling 300 points keeps the last point.

## 0.5.6 — 2027-01-02

### Fixed
- **Clearing a stored key reports failures and updates the UI immediately.** `SecretStore::remove` now handles KWallet 5 (`org.kde.kwalletd5`) as well as KWallet 6 (`org.kde.kwalletd6`) and `secret-tool`, verifies `removeEntry`/`hasEntry`/`secret-tool clear` results and returns an error — never a silent success — when a backend refuses or the entry remains. `Monitor::removeProviderSecret` and `disconnectProvider` propagate that error, and after a successful removal the provider snapshot is refreshed (`authStatus=missing_key`, `connection=not_configured`, `configured=false`, unavailable reason), immediately persisted to the snapshot cache and announced with `snapshotChanged`. The app and daemon return `ERROR: <reason>` to QML, which displays it instead of claiming the key was cleared.
- **OpenCode Go OAuth refresh is serialized across processes.** Refreshing/rotating the token set now takes an advisory `flock` on `<dataDir>/opencode-auth.lock` (removed when the refresh finishes), re-reads the stored token set inside the critical section and reuses a token already rotated by a parallel daemon/app/`aium-ctl` process instead of replaying a stale refresh token. The rotated token is saved to the secret store while the lock is held and verified by reading it back.
- **Hermes refresh write failures are no longer silent.** `HermesProvider::saveTokenSet` returns the secret-store error; when a refreshed token cannot be persisted the snapshot reports `authStatus=unknown`, `connection=error` with the storage error in `error`/`details` instead of continuing with an unsaved session.

### Added
- Regression tests: KWallet 5/6 and `secret-tool` removal (confirmed success, idempotent missing entry, backend failures) using a private test D-Bus service and fake `secret-tool`; two concurrent OpenCode OAuth refreshes perform a single rotation and leave no lock file behind; Hermes refresh save failure propagates to the snapshot; clearing a provider secret immediately updates the snapshot and cache and emits `snapshotChanged`.

## 0.5.5 — 2027-01-02

### Fixed
- **Notification dedupe no longer drops undelivered alerts.** `NotificationEngine::evaluate` now only returns event candidates and never writes the dedupe table; `Monitor` marks a notification as sent via `confirmSent` only after `NotificationSender::send` confirms the freedesktop `Notify` D-Bus call succeeded. `NotificationSender` uses a bounded synchronous call and treats both a missing `org.freedesktop.Notifications` daemon and D-Bus errors as failures, so the same alert is retried on the next evaluation instead of being permanently lost. Repeated failures for one event are logged once until delivery succeeds, and the diagnostics report a `notificationFailures` counter.
- **Localized notification content.** Notification titles and bodies are read from the shared i18n catalogs (`i18n/en.json`, `i18n/pl.json`) according to `AppSettings.language`, including the renewal date format and percent formatting. English remains the fallback for unknown languages or keys.

### Added
- Regression tests: candidate evaluation stays unmarked until `confirmSent`, failed sender retries on later evaluations while success dedupes, and PL/EN notification content (threshold, exhausted, low balance, renewal date format, authorization loss).

## 0.5.4 — 2027-01-02

### Fixed
- **Atomic, private config and cache writes.** `SettingsStore::save`, corrupt-config backups and `Monitor::persistSnapshot` now write through `QSaveFile` with `setDirectWriteFallback(false)`, owner-only `0600` file permissions and `0700` config/cache directories. A failed write leaves the previous config or snapshot untouched instead of removing it first.
- **Corrupt configuration is preserved and reported.** When `config.json` is unreadable, invalid JSON or not a JSON object, `SettingsStore::loadWithInfo` stores the original bytes as `config.json.corrupt-<timestamp>` (0600) and returns defaults with an error; `Monitor::initialize` reports it in diagnostics (`configError`, `configBackup`) rather than overwriting the only copy silently. Defaults are written only after the backup succeeded.

### Added
- **Range validation with explicit feedback.** `AppSettings::withDefaults` now validates `refreshSeconds` (30..86400), `historyRetentionDays` (1..3650), thresholds (`0 < warn < high < critical <= 100`), non-negative exchange rates, budgets and low-balance thresholds, plus per-provider refresh intervals, and returns every normalization as a warning (`configWarnings` in diagnostics). `AppSettings::validate` and `SettingsStore::save` reject out-of-range values instead of silently rewriting them, and `Monitor::updateSettings` returns the validation error to the UI.
- Regression tests for missing config defaults, corrupt JSON backup + diagnostics, private atomic saves (failed write keeps old file), private snapshot cache and validation boundaries.

## 0.5.3 — 2027-01-02

### Fixed
- **Provider backoff now covers degraded errors.** Snapshots with `connection == "degraded"` and a non-empty error (for example Claude/Codex HTTP 403 or 429 rate limits, OpenRouter/API-key permission errors) increment the provider error counter and schedule exponential backoff (2× per failure, 30 s minimum, 1800 s cap) instead of resetting the interval and retrying every few minutes. A real success (`online`, or `degraded` without an error) still resets the counter.
- **Retry-After is honoured.** `HttpClient` parses the `Retry-After` header (seconds or HTTP date) on 429/503 responses; Claude, Codex, OpenRouter and Hermes propagate it with rate-limit snapshots, and `Monitor` uses it for `nextDue` when it asks for a longer wait than the computed backoff (never blocking the UI).
- **Saving unrelated settings no longer resets provider schedules.** `Monitor::reloadProviders` preserves each provider's error count and `nextDue` when its configuration and effective refresh interval are unchanged, so changing the theme, thresholds or exchange rates no longer clears backoff or triggers an immediate network fetch. Changing a provider's own settings still reloads and reschedules it.

### Added
- Regression tests in `tests/test_monitor.cpp`: degraded 403/429 backoff growth and cap, Retry-After override rules, success reset, `backoffSeconds` minimum boundary, and `updateSettings` preserving schedule/error state for unchanged providers while provider config changes still reload.

## 0.5.2 — 2027-01-02

### Fixed
- **History no longer records cumulative per-model totals as today's usage.** `HistoryStore::recordSnapshot` now writes only genuine provider-reported daily series (`snapshot.daily` with a valid date) into `daily_usage`. Providers without a daily series (for example GitHub Copilot, whose billing API only exposes a month-to-date aggregate) previously had their whole month written into today's row on every poll, inflating history and losing days. Monthly usage stays in the snapshot (`models`, `costMonth`).
- **Zero/partial snapshots can no longer wipe history.** All-zero daily rows and rows with an invalid date are skipped, so a failed or partial snapshot never overwrites an existing day's tokens/costs.

### Added
- Regression tests in `tests/test_history.cpp`: cumulative model totals without a daily series write no `daily_usage` row, a Copilot `parseAiCreditUsage` snapshot keeps `hasTokens`/`costMonth` with no daily history, and a real daily point still upserts the same day while all-zero/invalid rows are ignored.

## 0.5.1 — 2027-01-02

### Fixed
- **Deterministic OpenAI and Anthropic cost parser tests.** `OpenAIProvider::parseCosts` and `AnthropicProvider::parseCosts` accept an optional reference date (defaulting to the current date, so production behavior is unchanged). Cost tests use fixed dates and cover day, week and month boundaries plus the month-start regression where a bucket 10 days ago belongs to the previous month and must not be counted in the monthly total.

## 0.5.0 — 2026-12-26

### Added
- **Settings → About tab** (`O programie` in Polish): shows the current app version read from the build (`AIUM_VERSION`, same source as `aium-ctl version`), a short description, daemon connection status, clickable project website and GitHub links, and a Copy version info button for bug reports. No network calls are made when opening the tab.

## 0.4.3 — 2026-12-26

### Fixed
- **Plasma applet polling no longer puts provider work in plasmashell’s polling path.** The applet now requests a compact daemon payload via `aium-ctl applet-json`; the CLI only talks to the daemon over D-Bus with a 1.2 s timeout and otherwise reads the cached snapshot file. It never falls back to a direct provider refresh (network requests, KWallet, SQLite and CLI subprocesses like `agy`) while polling from plasmashell.
- Applet polling now allows only one in-flight request, guards it with a 12 s watchdog timeout, and backs off on failures (60 s → 120 s → 300 s, reset on success). Manual refresh uses `aium-ctl refresh --no-direct` and re-reads the snapshot after the daemon request.
- The applet skips JSON parsing and provider model/UI rebuilds when the payload is unchanged, and the 30 s countdown timer runs only while the popup is expanded; the panel/tooltip bindings no longer re-evaluate on every countdown tick.
- **Daemon:** added `appletJson()` (compact, deterministic payload without `providerTypes`/`subscriptions`), persisted the snapshot cache at daemon start so the applet has cached data immediately, and hardened the user unit with `Nice=5`, `CPUQuota=20%`, `MemoryHigh=192M`, `MemoryMax=256M`, `RestartSec=10` and a 5-restarts/300 s start limit (plus `TimeoutStopSec=5`).
- **CLI:** added `aium-ctl applet-json` and `--no-direct`/`--cached` for `snapshot` and `refresh`; snapshot/applet D-Bus lookups use a 1.2 s timeout.

## 0.4.2 — 2026-12-24

### Fixed
- The Plasma 6 applet header now shows the last sync time in the system’s local timezone (CET/CEST) instead of displaying the UTC hour with a hardcoded “UTC” suffix; the stored/API timestamp remains ISO 8601 UTC with an explicit `Z`.

## 0.4.1 — 2026-12-23

- **New brand icon:** app, tray, Plasma 6 applet, desktop entry and package icons use the new gauge mark (new full-colour icon on a dark tile and a recolourable symbolic variant kept legible at 16, 24 and 32 px).
- **Website branding:** `aiusage.atomcode.pl` uses the new `favicon.svg`, `favicon.ico`, 16/32/48/180/192/512 px PNG icons and the 1200×630 OpenGraph image with `og:image` / `twitter:image` metadata; header, hero and footer use the updated logo.
- **Sharper screenshots:** the six website captures were re-rendered from the running app at 2× HiDPI resolution with synthetic sample data only (no API keys or tokens) and keep their natural aspect ratio without upscaling.
- **Docs:** README screenshot gallery uses the refreshed captures.

## 0.4.0 — 2026-12-22

- **Official one-command Linux installer (`install.sh`, https://aiusage.atomcode.pl/install.sh):** detects the distribution/architecture, downloads the latest stable GitHub Release, verifies the Ed25519-signed `SHA256SUMS` and package SHA-256, then installs the native `.pkg.tar.zst` package via `pacman -U` on Arch/Garuda/CachyOS/EndeavourOS/Manjaro, `.rpm` via `dnf` on Fedora or `.deb` via `apt` on Debian/Ubuntu. Re-running is idempotent and preserves user configuration/history; `--uninstall` keeps user data and `--purge` removes config, history and cache. Legacy unmanaged installs are migrated safely.
- **Release pipeline:** every new stable release now builds and attaches the Arch package and signs `SHA256SUMS` as `SHA256SUMS.sig` (Ed25519); the website shows the installation command with a copy button and readable script link, and README/README.pl/docs document installation, updates, manual packages and uninstall.
- **Website:** installation, compatibility and download sections show the one-command installer, copy button, Arch package and signed checksums while keeping manual `.deb`/`.rpm`/`.tar.gz` downloads.

## 0.3.5 — 2026-12-22

### Fixed
- Plasma 6 applet settings buttons now open the real AI Usage Monitor settings window instead of the Plasma applet configuration dialog. The header settings icon opens Settings → Integrations, each provider’s configure/sign-in icon opens that provider’s configuration directly, and “Add provider” opens the integrations management section. The applet’s native Plasma configuration remains available from the standard KDE context menu.
- `aium-app` is now single-instance: a second launch (for example from the applet) forwards its arguments over a local socket to the running window, which is raised and switched to the requested settings section/provider or setup wizard instead of opening another window. Added `--settings-section`, `--settings-provider` and `--settings-advanced` command-line options (environment variables still work for tests).

## 0.3.4 — 2026-12-22

### Fixed
- Saving/testing an API token is no longer disabled while a browser sign-in is pending: the provider editor keeps “Save and test” usable, and using it cancels the pending browser sign-in for that provider first.

## 0.3.3 — 2026-12-22

### Fixed
- OpenCode Go browser sign-in opened no usable page: the live device endpoint returns a root-relative `verification_uri_complete` (`/console/device?user_code=…&client_id=opencode-cli`), which the app passed straight to the browser. It now resolves relative verification URIs against the console origin and rejects invalid/non-HTTP(S) URLs, and the login-flow test covers the relative form.
- Stuck “Waiting for browser sign-in…” state blocked other actions: browser login can now be cancelled from the provider details and provider editor, starting a sign-in for another provider no longer silently does nothing, and the provider editor’s busy state only applies to the provider currently signing in, so saving/testing an API token is not blocked by an abandoned browser login.

## 0.3.2 — 2026-12-22

### Fixed
- `test_loginflow` no longer talks to an installed AI Usage Monitor daemon when run on a desktop with an active session bus. Previously the test only unset `DBUS_SESSION_BUS_ADDRESS`, but libdbus autolaunch still discovered the real session bus, so the app controller attached to the installed daemon and its own config; the OpenCode device-code request went to the real console instead of the mock server and the Codex callback was rejected by the daemon. The Garuda installer's test step therefore failed on machines where the daemon service was already installed and running.
- `AppController` accepts `AIUM_FORCE_LOCAL=1` to skip session-bus daemon discovery and always use the in-process monitor; login-flow tests now set it and point `DBUS_SESSION_BUS_ADDRESS` at a private nonexistent socket.

## 0.3.1 — 2026-12-22

### Fixed
- ChatGPT/Codex refresh now runs under the shared Codex `auth.lock` with a re-read inside the lock, preserving unknown fields with atomic 0600 writes; a failed refresh no longer modifies the CLI credential file. In-app browser login stores its own session in KWallet/Secret Service and shares an existing Codex CLI session in place without copying rotating refresh tokens or overwriting existing CLI auth.
- HTTP 403/429/5xx, malformed responses and network failures are no longer reported as expired authorization: only permanent OAuth rejection (401/rejected refresh) marks expired. In-app token exchange rejects forged callback state, validates redirect/verifier fields and reports one inline failure message without tokens.
- OpenCode Go prefers the live v2 `opencode.db` credential ahead of stale legacy `auth.json`, supports browser device sign-in with token rotation in KWallet, and no longer mislabels 403/429/5xx as expiry. Claude Code refreshes expired OAuth under a file lock and distinguishes expired OAuth from rejected API keys.
- Added deterministic OAuth/JWT/refresh/locking, mock-provider, browser PKCE callback/state and app-session tests (`test_codexauth`, `test_loginflow`, extended `test_providers`/`test_monitor`), while retaining existing version-consistency checks.

## 0.3.0 — 2026-12-22

### Fixed
- Plasma 6 applet popup: removed the horizontal scrollbar and clipping, made height content-driven and capped to the available screen work area (respecting availableScreenRect), kept header/pin and “Add provider” reachable, enabled vertical wheel/touchpad scrolling through first and last provider, fixed expand/collapse height updates, corrected used/remaining percentage math for non-100 and currency limits, removed duplicated subscription/provider names and balance, and added a compact direct “Sign in again / Configure” action for failed or unauthorized providers. Row width, spacing and alignment now follow the popup width and scale. Verified in a rootless Plasma 6 plasmoidviewer/plasmawindowed runtime across widths, scales, themes, languages and 0–8 providers.
- Settings layout: provider list and selected-provider form are independent scroll areas; ScrollViews bind contentHeight to inner content, disable horizontal scrolling, and support mouse wheel, touchpad and keyboard (PageUp/PageDown, Ctrl+Up/Down); expanded Advanced options, Diagnostics raw JSON and footer actions are fully reachable without clipping at narrow sizes and on resize.
- Provider details, Subscriptions, History and Setup Wizard use the same content-driven ScrollView pattern; long provider lists adapt their row budget to window height; headers/tabs/buttons wrap or elide without horizontal overflow.
- Authorization: OpenCode Go reuses active credentials from `~/.local/share/opencode/auth.json` or the active `credential` row in `~/.local/share/opencode/opencode.db` (including `opencode-go` and `opencode` integration ids), stores OAuth tokens through the secret backend, refreshes them automatically, and supports an in-app device-code browser login that polls safely and opens the system default browser. Codex reads `~/.codex/auth.json`, refreshes expired access tokens via the OAuth token endpoint while preserving unknown fields and 0600 permissions, shows a clear re-login banner when expired, and supports PKCE browser login with a loopback callback (state/CSRF validation) writing the CLI-compatible auth file. Login failures surface one inline message instead of duplicates. Existing CLI sessions are never modified during detection; only explicit user login/refresh writes tokens.
- Limit presentation: one bar per independent limit with used/remaining toggle, remaining amount, reset countdown, renewal date, balance/credits, and no fake 0% for unavailable data. Usage-only limits (for example Copilot AI credits) are labelled “Used: …” without a misleading cap, local CLI token statistics are collapsed under a separate “Local CLI statistics” section with an explicit disclaimer, and duplicate provider/subscription names are removed.
- Polish localization: clearer “Widok: wykorzystane/pozostałe limity”, day pluralization in countdowns, and consistent limit/reset wording.
- Update lifecycle: `install-garuda.sh` removes stale applet package files before install, verifies installed `aium-ctl`, applet metadata and running daemon versions, restarts the user service, clears the Plasma QML cache and restarts plasma-plasmashell when active. Added `tests/check_versions.py` to enforce CMake, applet metadata, Arch/Fedora packaging, CHANGELOG and website version consistency.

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
