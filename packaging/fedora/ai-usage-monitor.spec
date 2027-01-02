Name:           ai-usage-monitor
Version:        0.5.22
Release:        1%{?dist}
Summary:        Native KDE Plasma 6 monitor for AI subscriptions, quotas and usage
License:        GPL-3.0-or-later
URL:            https://github.com/Atom-66/AI-Usage-Monitor
Source0:        %{url}/archive/refs/tags/v%{version}.tar.gz

BuildRequires:  cmake
BuildRequires:  ninja-build
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtdeclarative-devel
BuildRequires:  qt6-qtsvg-devel
Requires:       qt6-qtbase
Requires:       qt6-qtdeclarative
Requires:       qt6-qtsvg
Recommends:     kwalletmanager5

%description
Compact KDE Plasma 6 applet and standalone system tray application that monitors
AI subscription limits, reset timers, balances and costs using official APIs and
existing authorized CLI sessions.

%prep
%autosetup -n AI-Usage-Monitor-%{version}

%build
%cmake -DCMAKE_BUILD_TYPE=Release
%cmake_build

%check
ctest --test-dir %{_vpath_builddir} --output-on-failure

%install
%cmake_install

%files
%license LICENSE
%doc README.md README.pl.md CHANGELOG.md
%{_bindir}/aium-app
%{_bindir}/aium-ctl
%{_bindir}/aium-ctl-plasma
%{_bindir}/aium-daemon
%{_datadir}/applications/ai-usage-monitor.desktop
%{_datadir}/icons/hicolor/scalable/apps/ai-usage-monitor.svg
%{_datadir}/icons/hicolor/symbolic/apps/ai-usage-monitor-symbolic.svg
%{_datadir}/plasma/plasmoids/io.github.atom66.aiusagemonitor/
%{_datadir}/dbus-1/services/io.github.atom66.AIUsageMonitor.service
%{_datadir}/systemd/user/ai-usage-monitor-daemon.service
%{_datadir}/ai-usage-monitor/

%changelog
* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.22-1
- Final cleanup: removed Qt 6.8 deprecation warnings (QTimeZone::UTC), dead HistoryStats stub, unused SecretStore::maskSecret, unused Components.qml resource and unused autostart desktop entry; HTTP User-Agent now uses AIUM_VERSION; HttpClient::parseJson shared by response parsing.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.21-1
- Regression test coverage: HttpClient status/timeout/Retry-After tests with a local mock server; notification D-Bus failure keeps dedupe retryable; secret removal clears memory; monthly forecast and reset boundaries; UsageView empty state QML test; read-only direct CLI commands and export; explicit TZ CTest variants; fixed HTTP-date Retry-After parsing with GMT.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.20-1
- Release integrity: the release workflow refuses to overwrite an existing published release (no --clobber), never creates tags implicitly, verifies the deterministic source tarball against the PKGBUILD SHA-256, builds the Arch package with checksum verification, and build-packages.sh builds every available format while reporting missing tools explicitly.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.19-1
- Localization EN/PL: tray menu and tooltips, notifications and user-visible backend messages (errors, details, unavailable reasons, notes, provider type descriptions, conversion notes) follow the application language; limit names are translated through a single i18n source shared by the app and the Plasma applet; check_i18n.py now detects missing/unused keys and hardcoded QML strings.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.18-1
- Plasma 6 applet: panel and tooltip now follow the used/remaining mode like the popup (readable remaining/used label), the applet language comes from the application setting included in the applet payload with Qt.locale fallback, limit names are generated from i18n translations, and subscription renewal dates are formatted in local time.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.17-1
- Subscriptions UI: shared validation for manual subscription name, price, currency and dates; calendar dates are stored as noon UTC and rendered as the same day in every timezone; inline field errors block invalid saves; Settings advanced editor uses the same logic and links to the Subscriptions tab; provider selection stays in sync with the provider list.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.16-1
- History UI: token chart uses a single token scale (cost never inflates the max), reloads on snapshot changes and when the tab/window returns, shows a localized empty state instead of zero tiles, formats costs per currency without mixing, and keeps 90-day charts and long names readable with scrolling and label thinning.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.15-1
- Main UI: refresh all visible reset/renewal countdowns every 30 s without new network requests, guard snapshot/translation/provider-types JSON parsing (keep previous data and show a localized error instead of throwing), and color success/error/progress status messages by their real kind.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.14-1
- Settings/Wizard UI: show real save and secret-storage results (errors no longer masked by testing/saved messages), validate thresholds/amounts/percentages/currencies/dates/URLs before saving, refresh diagnostics on entry and snapshot changes with loading/error/empty states, and keep the theme in sync after asynchronous daemon connection.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.13-1
- UI stability: all daemon calls from the app run asynchronously over D-Bus (QDBusPendingCallWatcher) and report results/errors via signals, startup no longer waits synchronously for a slow daemon, history/diagnostics/export/settings show loading and error states in QML, and diagnostics no longer creates a writable Monitor fallback.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.12-1
- CLI aium-ctl: snapshot --direct is read-only (no history/cache/notification/dedupe writes), refresh --direct <providerId> refreshes only that provider, --json selects compact JSON uniformly, invalid options/arguments exit with status 2 and direct timeouts fail with status 1.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.11-1
- Security: OpenCode Go device login and OAuth refresh now require https (or http only on localhost/private LAN) for consoleUrl/baseUrl, reject URLs with embedded credentials, and verify that the server-supplied verification URL stays on the configured console origin.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.10-1
- Providers: Copilot monthly-only costs no longer display fake $0.00 today/week, OpenRouter reports /key parse errors even when /credits is forbidden, OpenAI/Anthropic cost parsers keep currencies separate, and naive ISO timestamps convert from local time to UTC with UTC cost-bucket dates.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.9-1
- Hermes local statistics: active Kanban tasks counted across the legacy database and every board database (read-only, damaged databases skipped), daily costs use actual_cost_usd with estimated_cost_usd fallback, and setup detection respects a configured Hermes database path.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.8-1
- Local logs and databases: incremental per-file cache for Claude Code and Codex logs (mtime/size/offset, only appended lines parsed), Claude message.id/uuid dedupe and cache_creation token statistics, Codex event-timestamp daily attribution with correct request counts, and cached SQLite local statistics for OpenCode Go and Hermes that refresh when the database changes.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.7-1
- History: costs grouped by currency (no cross-currency sums, UI and daily chart updated), local-midnight range boundaries, current-period forecasts for daily/weekly/monthly resets, and downsampling that keeps the latest point.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.6-1
- Secrets and OAuth: key removal now handles KWallet 5 and 6 plus secret-tool, verifies the backend result, surfaces errors in the UI and immediately refreshes the provider snapshot; OpenCode Go token refresh is serialized with a per-dataDir flock that reuses already-rotated tokens; Hermes refresh write failures are reported in the snapshot instead of continuing silently.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.5-1
- Notifications: dedupe is recorded only after a confirmed send (synchronous D-Bus result), failed deliveries such as a missing notification daemon are retried instead of being lost, recovery is silent (logged once per event), and notification titles/bodies plus date/percent formats follow the app language (EN/PL).

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.4-1
- Config/cache safety: atomic QSaveFile writes with 0600 files and 0700 directories, corrupt config preserved as config.json.corrupt-<timestamp> and reported in diagnostics, strict range validation for refresh/retention/thresholds/budgets/rates instead of silent rewrites.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.3-1
- Stability: degraded provider errors (HTTP 403/429) now count toward exponential backoff (30 s min, 1800 s cap) and honour Retry-After; unrelated settings saves keep provider schedules and backoff counts instead of forcing an immediate fetch.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.2-1
- History: only genuine provider daily series are stored in daily_usage; cumulative per-model totals (e.g. GitHub Copilot month-to-date) no longer overwrite today's row, and all-zero/partial snapshot rows are ignored.

* Sat Jan 02 2027 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.1-1
- Deterministic OpenAI/Anthropic cost parsing tests with injectable reference date and month-boundary regression coverage.

* Sat Dec 26 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.5.0-1
- Settings: new About tab showing the app version, daemon connection status, description, project links and a copy-version-info button.

* Sat Dec 26 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.4.3-1
- Plasma applet polls a lightweight daemon/cache payload with timeouts, in-flight guard and backoff; never starts a direct provider refresh inside plasmashell.
- Daemon appletJson() compact payload, cache written at daemon start, and systemd CPU/memory/restart limits.

* Thu Dec 24 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.4.2-1
- Show the Plasma applet last-sync time in the system local timezone instead of UTC.

* Wed Dec 23 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.4.1-1
- Refresh app, tray, Plasma applet and website branding with the new gauge logo and favicon icon set.
- Re-render website screenshots at HiDPI resolution (sample data only); add favicon PNG/ICO, apple-touch icon and OpenGraph image metadata.

* Tue Dec 22 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.4.0-1
- Official one-command installer at https://aiusage.atomcode.pl/install.sh with Ed25519-signed checksums and native Arch .pkg.tar.zst package.

* Tue Dec 22 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.3.5-1
- Plasma 6 applet settings/provider/Add provider buttons open AI Usage Monitor settings; single-instance aium-app forwards activation and switches settings section/provider in the existing window.

* Tue Dec 22 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.3.4-1
- Keep Save and Test usable during a pending browser sign-in and cancel that sign-in when testing an API token.

* Tue Dec 22 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.3.3-1
- Resolve relative OpenCode device verification URIs against the console origin; add cancel for browser sign-in and scope its busy state to the signing-in provider.

* Tue Dec 22 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.3.2-1
- Isolate login-flow tests from an installed daemon/session bus (AIUM_FORCE_LOCAL) so installer tests pass on desktop hosts.

* Tue Dec 22 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.3.1-1
- ChatGPT/Codex and Claude OAuth refresh safety: shared file locks, atomic 0600 writes preserving unknown fields, app sessions in KWallet, 403/429/5xx no longer reported as expired.
- OpenCode Go late-v2 credential precedence and browser device sign-in; regression tests for refresh, locking, PKCE callback/state and login flows.

* Tue Dec 22 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.3.0-1
- UI ergonomics, responsive layouts, theme-aware symbolic applet icon and content-sized Plasma popup.
- Settings reorganised into Integrations, General and Diagnostics; clearer provider setup and diagnostics.

* Tue Dec 22 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.2.1-1
- Fix remote Hermes auth test failing with Qt 6.12 header casing; restart daemon on update

* Tue Dec 22 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.2.0-1
- Setup wizard, provider management overhaul, remote Hermes read-only API with browser PKCE

* Tue Dec 22 2026 Atom-66 <wojtekkrawiec66@gmail.com> - 0.1.0-1
- Initial release