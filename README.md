# AI Usage Monitor

Native Linux / KDE Plasma 6 manager for monitoring AI subscriptions, quotas and usage.
Instead of brightness sliders, the compact panel shows usage bars for each AI service,
remaining allowance, reset countdowns and subscription information.

[Website](https://aiusage.atomcode.pl) · [Polska wersja README](README.pl.md) · [Provider analysis](docs/PROVIDER_INTEGRATION.md) ·
[Architecture](docs/ARCHITECTURE.md) · [Installation](docs/INSTALL.md)

![AI Usage Monitor main panel](docs/screenshots/usage.png)

## Features

- **Compact KDE Plasma 6 applet** (`io.github.atom66.aiusagemonitor`) with a panel icon,
  popup panel, optional selected limit percentage in the panel, pin action, native
  Plasma Components/Kirigami theming (automatic light/dark), refresh and settings.
- **Standalone system tray application** (`aium-app`) for other Linux desktop
  environments, sharing the same backend and design.
- **Background daemon** (`aium-daemon`, session D-Bus
  `io.github.atom66.AIUsageMonitor`) with cache, scheduling, exponential backoff,
  suspend/resume handling and notifications.
- **Provider capability model**: each provider declares what it can report; the UI
  adapts. Missing data is shown as “Unavailable” with the reason, never as 0%.
- **Multiple independent limits per provider** (rolling 5-hour, daily, weekly, monthly,
  model-specific, API key caps, user budgets) with separate semantics instead of one
  blended percentage.
- **Non-interactive progress bars** with configurable thresholds (default 60% yellow,
  80% orange, 95% red) and a used/remaining switch.
- **Subscriptions manager**: active subscriptions, prices, renewal dates, time to
  renewal, totals per currency (never summed across currencies without conversion),
  and manual entry clearly marked as MANUAL vs AUTO.
- **History and statistics**: daily/weekly/monthly usage, costs, tokens, per-provider
  and per-model comparison, limit history, estimated burnout projections (labelled as
  estimates), retention settings and JSON export.
- **Native notifications** with deduplication: 80%/95%/100% thresholds, limit resets,
  upcoming renewals, low balance, budget alerts and lost authorization — configurable
  globally and per provider.
- **Security**: secrets only in KWallet/Secret Service (or environment variables /
  existing CLI credential files, which are read only at the user's choice), no
  telemetry, no model calls for monitoring, no purchases or subscription changes.
  Codex/Claude OAuth refresh uses the official token endpoints under an inter-process
  file lock, preserves unknown credential fields and writes atomically; rotating
  Codex CLI refresh tokens are shared in place, never copied into a second store.
- **English (default) and full Polish translation**.

## Verified integrations (v0.2.0)

| Provider | What is read | Auth | 0.1.0 verification |
|---|---|---|---|
| **OpenCode Go** | Rolling 5-hour, weekly and monthly windows + reset times from `GET /zen/go/v1/usage`; available models; local OpenCode session stats from its SQLite DB | OpenCode Console browser device sign-in, `OPENCODE_GO_API_KEY`, key file, KWallet, or existing OpenCode v2 CLI session (read-only) | **Verified live**; browser sign-in and credential fallback tested |
| **Google Antigravity** | Gemini and Claude/GPT shared pools (5-hour + weekly), reset times, models per pool from `agy usage --json` | Existing `agy login` | **Verified live** |
| **GitHub Copilot** | Monthly AI credits usage, tokens and per-model breakdown from the official GitHub billing API | GitHub PAT with billing/Plan read | **Verified live** |
| **Hermes Agent** | Tokens by model/provider/project, active agents/tasks, costs when recorded; local read-only SQLite or remote read-only dashboard API | None (local) or browser PKCE sign-in (remote, tokens in KWallet) | **Verified live (local)**; remote API/parser + PKCE endpoint tested, full sign-in needs your account |
| **OpenRouter** | Account credits, API key spend day/week/month, key cap and budgets | API key (management key for `/credits`) | Implemented + parser tested; needs key |
| **DeepSeek API** | Prepaid balance (`/user/balance`) | API key | Implemented + parser tested; needs key |
| **OpenAI API** | Organization costs (`/v1/organization/costs`) | Admin API key | Implemented + parser tested; needs key |
| **Anthropic API** | Organization cost report | Admin API key | Implemented + parser tested; needs key |
| **ChatGPT / Codex** | 5-hour/weekly Codex windows, plan, credits/reset bank and reset times + local Codex session logs | Browser sign-in from Settings (PKCE, system default browser) or existing Codex CLI login (shared safely; automatic refresh) | Implemented + parser, refresh and lock tests; live sign-in needs your account |
| **Claude / Claude Code** | 5-hour/weekly/Opus/Sonnet windows + local Claude Code logs | Existing Claude Code login (automatic OAuth refresh) | Implemented + parser and refresh tests; needs login |
| **Google AI Pro / Gemini API** | No public usage/quota API exists → explicit unavailable state + manual subscription | — | Unavailable by design (verified) |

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
  `export`, `providers`, `settings get`).
- `aium-app` is the standalone tray/compact panel app; uses D-Bus or in-process fallback.
- Plasma 6 KPackage applet reads the lightweight `aium-ctl applet-json` payload (daemon/cache only, with backoff).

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
`scripts/build-packages.sh`. Arch `PKGBUILD` and Fedora `.spec` are in `packaging/`.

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
- Antigravity uses the existing `agy` login. ChatGPT/Codex can be connected directly
  from Settings (browser PKCE sign-in, or reuse an existing Codex CLI session).
  ChatGPT/Codex and Claude Code refresh expired OAuth tokens automatically through the
  official endpoints using a shared file lock and atomic writes; failed refreshes never
  overwrite credentials. Local CLI token history is shown separately from quota usage.
- Hermes integration reads local Hermes databases or connects read-only to a Hermes
dashboard URL you configure (browser PKCE sign-in; no address is embedded in the project).
- Manual subscription price/renewal data is marked **MANUAL**; automatic data is
  **AUTO** or **AUTO+MANUAL**.

## Known limitations in 0.2.0

- The KDE Plasma 6 applet package is installed by CMake and its QML uses Plasma 6 /
  Kirigami APIs, but the development host for 0.1.0 had no Plasma 6/KF6 runtime, so the
  applet was not executed inside plasmashell; the standalone app and daemon were
  tested for real under X11 (Xvfb) and a D-Bus session. Wayland support relies on the
  standard Qt 6 / Plasma components and was not runtime-tested on this host.
- OpenRouter, DeepSeek, OpenAI/Anthropic Admin APIs, Codex and Claude Code integrations
  are implemented against official/documented endpoints and covered by unit tests, but
  live verification requires the respective credentials/CLI logins. The real ChatGPT
  OAuth sign-in and Codex usage endpoint were probed on the build host (endpoint
  reachable; credential-gated operations rejected fake tokens correctly), but a
  completed account sign-in requires your browser session/account.
- Google AI Pro / Gemini API usage is not publicly exposed; the app shows it as
  unavailable and accepts manual subscription details.
- Per-model OpenRouter analytics (management API) is not queried.
- Full remote Hermes sign-in requires your own browser login to the configured dashboard; the authorization and token endpoints are tested against the live server but a completed login is account-specific.
- Remote Hermes over plain HTTP is accepted only for localhost/private LAN addresses; use HTTPS for public hosts.
- The 0.2.0 setup wizard and provider manager were exercised in the standalone app under X11; the Plasma applet changes are covered by static Plasma 6 QML checks and package installation, not a live plasmashell on the build host.

## License

GPL-3.0-or-later. Qt 6 (LGPL-3.0/GPL-3.0), KDE Frameworks/Plasma (LGPL-2.1+),
SQLite (public domain) and the freedesktop notification specification are compatible
with this license. Preserve third-party notices when redistributing.
