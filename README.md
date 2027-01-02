# AI Usage Monitor

Native Linux / KDE Plasma 6 manager for monitoring AI subscriptions, quotas and usage.
Instead of brightness sliders, the compact panel shows usage bars for each AI service,
remaining allowance, reset countdowns and subscription information.

[Website](https://aiusage.atomcode.pl) · [Polska wersja README](README.pl.md) · [Provider analysis](docs/PROVIDER_INTEGRATION.md) ·
[Architecture](docs/ARCHITECTURE.md) · [Installation](docs/INSTALL.md) · [Changelog](CHANGELOG.md)

![AI Usage Monitor main panel](docs/screenshots/usage.png)

## Features

- **Compact KDE Plasma 6 applet** (`io.github.atom66.aiusagemonitor`) with a panel icon,
  popup panel, optional selected limit percentage or remaining value in the panel (the
  used/remaining mode applies to the panel, tooltip and popup), pin action, native
  Plasma Components/Kirigami theming (automatic light/dark), refresh and settings.
  It uses the application language, localized limit names and local date/time formats.
- **Standalone system tray application** (`aium-app`) for other Linux desktop
  environments, sharing the same backend and design. Tray menu, tooltips and messages
  follow the selected language.
- **Background daemon** (`aium-daemon`, session D-Bus
  `io.github.atom66.AIUsageMonitor`) with cache, scheduling, exponential backoff
  (including degraded responses, HTTP 403/429 and `Retry-After`), suspend/resume
  handling and notifications.
- **Provider capability model**: each provider declares what it can report; the UI
  adapts. Missing data is shown as “Unavailable” with the reason, never as 0%.
- **Multiple independent limits per provider** (rolling 5-hour, daily, weekly, monthly,
  model-specific, API key caps, user budgets) with separate semantics instead of one
  blended percentage.
- **Non-interactive progress bars** with configurable thresholds (default 60% yellow,
  80% orange, 95% red) and a used/remaining switch.
- **Subscriptions manager**: active subscriptions, prices, renewal dates, time to
  renewal, totals per currency (never summed across currencies without conversion),
  and manual entry clearly marked as MANUAL vs AUTO. Manual dates are calendar dates
  that stay on the same day in every time zone.
- **History and statistics**: daily/weekly/monthly usage, costs, tokens, per-provider
  and per-model comparison, limit history, estimated burnout projections for the
  current reset period (labelled as estimates), per-currency cost lines, retention
  settings and JSON export.
- **Native notifications** with deduplication: 80%/95%/100% thresholds, limit resets,
  upcoming renewals, low balance, budget alerts and lost authorization — localized
  EN/PL, configurable globally and per provider. An alert is recorded as sent only
  after the notification was actually delivered; failed deliveries are retried.
- **Security**: secrets only in KWallet/Secret Service (or environment variables /
  existing CLI credential files, which are read only at the user's choice), no
  telemetry, no model calls for monitoring, no purchases or subscription changes.
  Codex/Claude and OpenCode Go OAuth refresh uses the official token endpoints under
  an inter-process file lock, preserves unknown credential fields and writes
  atomically with owner-only permissions; rotating CLI refresh tokens are shared in
  place, never copied into a second store. Service and OAuth URLs must use HTTPS
  (plain HTTP only for localhost/private LAN), embedded credentials are rejected and
  server-provided verification URLs must stay on the configured console origin.
  Configuration and cache files are written atomically with private permissions; a
  corrupt configuration is preserved as a backup and defaults are loaded with a
  diagnostic warning.
- **English (default) and full Polish translation** of the interface, tray menu,
  notifications, backend messages, provider descriptions and limit names.

## Verified integrations

| Provider | What is read | Auth | Verification status |
|---|---|---|---|
| **OpenCode Go** | Rolling 5-hour, weekly and monthly windows + reset times from `GET /zen/go/v1/usage`; available models; local OpenCode session stats from its SQLite DB | OpenCode Console browser device sign-in, `OPENCODE_GO_API_KEY`, key file, KWallet, or existing OpenCode v2 CLI session (read-only) | **Verified live**; browser device flow and CLI credential fallback tested |
| **Google Antigravity** | Gemini and Claude/GPT shared pools (5-hour + weekly), reset times, models per pool from `agy usage --json` | Existing `agy login` | **Verified live** |
| **GitHub Copilot** | Monthly AI credits usage, tokens and per-model breakdown from the official GitHub billing API (monthly-only totals; today/week are shown as unavailable) | GitHub PAT with billing/Plan read | **Verified live** |
| **Hermes Agent** | Tokens by model/provider/project, active agents/tasks, costs when recorded; local read-only SQLite or remote read-only dashboard API | None (local) or browser PKCE sign-in (remote, tokens in KWallet) | **Verified live (local)**; remote API/parser and PKCE endpoints tested, full sign-in needs your account |
| **OpenRouter** | Account credits, API key spend day/week/month, key cap and budgets | API key (management key for `/credits`) | Implemented, parser tested; **credential required** |
| **DeepSeek API** | Prepaid balance (`/user/balance`) | API key | Implemented, parser tested; **credential required** |
| **OpenAI API** | Organization costs (`/v1/organization/costs`) | Admin API key | Implemented, parser tested; **credential required** |
| **Anthropic API** | Organization cost report | Admin API key | Implemented, parser tested; **credential required** |
| **ChatGPT / Codex** | 5-hour/weekly Codex windows, plan, credits/reset bank and reset times + local Codex session logs | Browser sign-in from Settings (PKCE, system default browser) or existing Codex CLI login (shared safely; automatic refresh) | Implemented + parser, refresh and lock tests; **live sign-in needs your account** |
| **Claude / Claude Code** | 5-hour/weekly/Opus/Sonnet windows + local Claude Code logs | Existing Claude Code login (automatic OAuth refresh) | Implemented + parser and refresh tests; **login required** |
| **Google AI Pro / Gemini API** | No public usage/quota API exists → explicit unavailable state + manual subscription | — | **Unavailable by design** (verified) |

The monitor never presents ChatGPT/Claude/Google AI Pro consumer plans as paid API
limits, never equates Gemini API limits with Google AI Pro, and never double-counts
Hermes-reported usage with the same provider. See
[docs/PROVIDER_INTEGRATION.md](docs/PROVIDER_INTEGRATION.md) for the full analysis,
endpoints, limitations and request frequencies.

## Screenshots

| Subscriptions | History and estimates |
|---|---|
| ![Subscriptions](docs/screenshots/subscriptions.png) | ![History](docs/screenshots/history.png) |

| Provider details | Settings |
|---|---|
| ![Provider details](docs/screenshots/detail.png) | ![Settings](docs/screenshots/settings.png) |

Polish light theme, remaining-limit mode:

![Polish light theme](docs/screenshots/usage-pl-light.png)

## Architecture in short

- **C++20 / Qt 6 / QML / CMake**, static core library shared by daemon, CLI and app.
- `aium-daemon` owns providers, scheduling, SQLite history (`~/.local/share/ai-usage-monitor/history.db`),
  cache (`~/.cache/ai-usage-monitor/snapshot.json`) and D-Bus API.
- `aium-ctl` is the CLI helper (`snapshot --json`, `applet-json`, `refresh`, `diagnose`, `history`,
  `export`, `providers`, `setup-info`, `settings get`).
- `aium-app` is the standalone tray/compact panel app; uses D-Bus or in-process fallback.
- Plasma 6 KPackage applet reads the lightweight `aium-ctl applet-json` payload
  (daemon/cache only, language-aware, with backoff) and never starts provider requests
  from inside plasmashell.
- One EN/PL message catalog (`i18n/en.json`, `i18n/pl.json`) is embedded in the core,
  including backend messages and generated limit-name maps for the app and applet.

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Build and test

Requirements: CMake ≥ 3.21, Ninja, C++20 compiler, Qt 6.5+ (Core, DBus, Gui, Network,
Qml, Quick, QuickControls2, Sql, Svg, Test, Widgets), SQLite Qt driver.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Install (system prefix `/usr`, required for the D-Bus activation service path):

```bash
sudo cmake --install build --prefix /usr
```

Packages: `cd build && cpack -G DEB`, `cpack -G RPM`, `cpack -G TGZ`, or
`scripts/build-packages.sh` (builds every format whose tools are installed — DEB, RPM,
TGZ and the Arch package via `makepkg` — and reports missing tools explicitly instead
of skipping them silently; `--dry-run` lists what would be built, `--strict` fails on
missing tools). Arch `PKGBUILD` (pinned SHA-256 of the release source tarball) and
Fedora `.spec` are in `packaging/`.

### One-command install (Linux)

```bash
curl -fsSL https://aiusage.atomcode.pl/install.sh | bash
```

The public installer (readable before running at
<https://aiusage.atomcode.pl/install.sh> and in [`install.sh`](install.sh)) detects
the distribution and architecture, downloads the latest stable GitHub Release,
verifies the Ed25519 signature over `SHA256SUMS` and the SHA-256 of the package,
then installs the native package: Arch/Garuda/CachyOS/EndeavourOS/Manjaro use the
`.pkg.tar.zst` package with `pacman -U`; Fedora uses `.rpm`; Debian/Ubuntu use
`.deb`. It enables/restarts the user daemon, refreshes the Plasma applet caches and
preserves configuration, history and secrets on upgrades.

```bash
# Uninstall (keeps config, history and cache):
curl -fsSL https://aiusage.atomcode.pl/install.sh | bash -s -- --uninstall
# Uninstall and also delete config, history and cache:
curl -fsSL https://aiusage.atomcode.pl/install.sh | bash -s -- --uninstall --purge
```

Re-running the same command updates to the newest stable release. See
[docs/INSTALL.md](docs/INSTALL.md) for enabling the Plasma applet, daemon and
autostart.

## Usage notes

- Configure API keys in **Settings → Providers** (stored in KWallet/Secret Service) or
  via environment variables such as `OPENCODE_GO_API_KEY`, `OPENROUTER_API_KEY`,
  `GH_TOKEN`, `DEEPSEEK_API_KEY`, `OPENAI_ADMIN_KEY`, `ANTHROPIC_ADMIN_KEY`.
- Antigravity uses the existing `agy` login. ChatGPT/Codex and OpenCode Go can be
  connected directly from Settings (browser PKCE or device sign-in, or reuse an
  existing CLI session). ChatGPT/Codex, Claude Code and OpenCode Go refresh expired
  OAuth tokens automatically through the official endpoints using a shared file lock
  and atomic writes; failed refreshes never overwrite credentials. Local CLI token
  history is shown separately from quota usage.
- Hermes integration reads local Hermes databases or connects read-only to a Hermes
  dashboard URL you configure (browser PKCE sign-in; no address is embedded in the
  project). Custom `dbPath`, `projectsDb` and `kanbanDb` paths can be configured.
- Manual subscription price/renewal data is marked **MANUAL**; automatic data is
  **AUTO** or **AUTO+MANUAL**. Dates are validated as real calendar dates.
- The History view refreshes when the tab or window becomes active, shows an empty
  state instead of zero totals, keeps cost lines per currency and scales the chart by
  tokens only.
- Full release notes are in [CHANGELOG.md](CHANGELOG.md).

## Known limitations

- The Plasma 6 applet is verified in a rootless Plasma 6 `plasmoidviewer` /
  `plasmawindowed` runtime with synthetic snapshots (dark/light themes, English/Polish,
  0–8 providers, expand/collapse, scrolling and 100–200% scaling); full placement inside
  a running `plasmashell` panel and Wayland were not runtime-tested on the build host.
  The standalone app and daemon were tested under X11 (Xvfb) and a D-Bus session.
- OpenRouter, DeepSeek, OpenAI/Anthropic Admin APIs, Codex and Claude Code integrations
  are implemented against official/documented endpoints and covered by unit tests, but
  live verification requires the respective credentials/CLI logins. Codex browser PKCE
  sign-in, token refresh and usage parsing, and OpenCode browser device flow, were
  verified against local test servers; a completed real account sign-in requires your
  account.
- Google AI Pro / Gemini API usage is not publicly exposed; the app shows it as
  unavailable and accepts manual subscription details.
- Per-model OpenRouter analytics (management API `/api/v1/analytics/*`) is not queried.
- Full remote Hermes sign-in requires your own browser login to the configured
  dashboard; the authorization and token endpoints are tested against the live server
  but a completed login is account-specific.
- Plain `http://` is accepted only for localhost/private LAN addresses; public hosts
  must use HTTPS. URLs with embedded credentials are rejected, and server-provided
  verification URLs must match the configured console origin.

## License

GPL-3.0-or-later. Qt 6 (LGPL-3.0/GPL-3.0), KDE Frameworks/Plasma (LGPL-2.1+),
SQLite (public domain) and the freedesktop notification specification are compatible
with this license. Preserve third-party notices when redistributing.
