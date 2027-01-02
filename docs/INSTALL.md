# Installation

## Packages

Release assets include:

- `ai-usage-monitor-<version>-1-x86_64.pkg.tar.zst` — Arch / Garuda / CachyOS / EndeavourOS / Manjaro
- `ai-usage-monitor_<version>_amd64.deb` — Debian / Ubuntu / Linux Mint
- `ai-usage-monitor-<version>-1.x86_64.rpm` — Fedora / openSUSE / RHEL-family
- `ai-usage-monitor-<version>-Linux.tar.gz` — generic binary archive
- `SHA256SUMS` and `SHA256SUMS.sig` — checksums signed with the Atom-66 Ed25519 release key

One command on any supported Linux distribution (downloads and verifies the latest stable release, selects the native package, installs dependencies, enables the user service and preserves user data):

```bash
curl -fsSL https://aiusage.atomcode.pl/install.sh | bash
```

The installer is public and readable at <https://aiusage.atomcode.pl/install.sh> and [`install.sh`](install.sh).

Uninstall later (keeps config/history/cache by default):

```bash
curl -fsSL https://aiusage.atomcode.pl/install.sh | bash -s -- --uninstall
# or also delete config, history and cache:
curl -fsSL https://aiusage.atomcode.pl/install.sh | bash -s -- --uninstall --purge
```

Re-running the install command performs a safe upgrade to the latest stable release without duplicating files or services; legacy unmanaged installs are migrated automatically. Manual packages remain available and can also be built with `packaging/arch/PKGBUILD`, `packaging/fedora/ai-usage-monitor.spec`, `packaging/debian/` or `scripts/build-packages.sh` (`cpack -G DEB`).

### Debian / Ubuntu

```bash
sudo apt install ./ai-usage-monitor_0.5.18_amd64.deb
```

Runtime dependencies: Qt 6 (Core, DBus, Gui, Network, Qml, Quick, QuickControls2, Sql,
Svg, Widgets), SQLite Qt driver. Recommended: `kwallet6` (secure key storage) and
`plasma-workspace` (Plasma 6 applet).

### Fedora

```bash
sudo dnf install ./ai-usage-monitor-0.5.18-1.*.rpm
```

### Manual build and install

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
sudo cmake --install build --prefix /usr
```

The `/usr` prefix is required so the D-Bus activation service
(`/usr/share/dbus-1/services/io.github.atom66.AIUsageMonitor.service`) can find
`/usr/bin/aium-daemon`.

## KDE Plasma 6 applet

The CMake install places the KPackage in
`/usr/share/plasma/plasmoids/io.github.atom66.aiusagemonitor`.

1. Restart Plasma Shell or log out/in (or run `kbuildsycoca6` / restart plasmashell).
2. Right-click the panel → **Enter Edit Mode** → **Add Widgets…** → search for
   **AI Usage Monitor** → drag it onto the panel.
3. Click the icon to open the compact popup panel. Use the configure button to choose
   whether the selected limit percentage is shown next to the icon, whether remaining
   values are shown, and which provider/limit is displayed on the panel.
4. The pin button marks the popup as pinned (`Plasmoid.status` active); Plasma's own
   popup pin behavior also applies.
5. The applet reads snapshots via `aium-ctl applet-json`, which queries the daemon
   through session D-Bus (short timeout) and falls back to the cached snapshot file.
   It never starts a direct provider/network refresh from inside plasmashell, and it
   backs off when the daemon is unavailable so idle polling stays lightweight.
   It does not talk to provider APIs directly.

Plasma 6/Kirigami automatically handles light/dark themes and both Wayland and X11
sessions; the applet uses only standard Plasma Components, Kirigami theme roles and
Plasma5Support executable data source.

## Standalone app and background service

Run the standalone app from the application menu or:

```bash
aium-app
```

It starts the tray icon and compact window. If the D-Bus daemon is running it connects
to it; otherwise it runs the monitor in-process.

Enable the background daemon for the current user (recommended):

```bash
systemctl --user daemon-reload
systemctl --user enable --now ai-usage-monitor-daemon.service
```

D-Bus activation will also start the daemon on demand when the applet or `aium-ctl`
queries it. The daemon is session-scoped and uses negligible resources between
refreshes (default 5-minute interval; countdowns are computed locally without network
requests).

Autostart can also be toggled in the app's Settings (`~/.config/autostart/ai-usage-monitor.desktop`).

## Configuration

- User config: `~/.config/ai-usage-monitor/config.json` (contains no secrets).
- History database: `~/.local/share/ai-usage-monitor/history.db`.
- Snapshot cache: `~/.cache/ai-usage-monitor/snapshot.json`.
- Secrets: KWallet (wallet `kdewallet`, folder `ai-usage-monitor`) or Secret Service
  via `secret-tool`. Environment variables and existing CLI key files are read as
  configured alternatives. On a system without KWallet/Secret Service keys are not
  persisted (except through environment/CLI files).
- CLI helper:

```bash
aium-ctl snapshot --json     # current snapshot (daemon, cache, or direct); compact JSON
aium-ctl snapshot            # same snapshot, indented JSON
aium-ctl snapshot --json --no-direct  # daemon/cache only, never fetch directly
aium-ctl applet-json         # lightweight applet payload (daemon/cache only)
aium-ctl snapshot --direct   # read-only fetch: no history/cache/notification writes
aium-ctl refresh             # trigger refresh via daemon (or direct fallback)
aium-ctl refresh <id>        # refresh only the selected provider
aium-ctl refresh <id> --direct # fetch only that provider directly
aium-ctl refresh --no-direct # trigger daemon refresh only
aium-ctl diagnose            # diagnostics (never prints secrets)
aium-ctl history 30          # history/statistics JSON (days 1-3650)
aium-ctl export 30 out.json  # export history
aium-ctl providers           # provider types and capabilities
```

`--json` selects compact single-line JSON for every JSON command; without it the
output is indented JSON regardless of whether data came from the daemon, cache or a
direct fetch. Unknown options, invalid `days`/paths and unknown `settings`
subcommands exit with status 2; runtime failures and direct-fetch timeouts exit with 1.

## Provider authentication

- **OpenCode Go**: store `OPENCODE_GO_API_KEY` in KWallet via Settings → Providers, use
  the browser **Sign in to OpenCode Go** device flow, export `OPENCODE_GO_API_KEY`, or
  point `options.keyFile` at an existing key file. An existing OpenCode v2 CLI session
  in `~/.local/share/opencode/opencode.db` (or legacy `auth.json`) is detected read-only.
- **OpenRouter**: `OPENROUTER_API_KEY` (management/owner key for `/credits` balance).
- **Google Antigravity**: sign in once with `agy login`; no extra key is needed.
- **GitHub Copilot**: `GH_TOKEN` with billing/Plan read permission, or store the token
  in Settings.
- **Hermes Agent**: no configuration needed for local Hermes; optional custom
  `dbPath`, `projectsDb`, `kanbanDb` in provider options.
- **Codex / Claude Code**: sign in from Settings with **Zaloguj / Zaloguj ponownie**
  (opens the system default browser; Codex uses official PKCE on a loopback port and
  stores the app session only in KWallet/Secret Service), or reuse an existing
  `codex login` / Claude Code session. Existing CLI sessions keep rotating refresh
  tokens in place; refresh uses the official endpoints under a file lock and never
  overwrites credentials on failure. **Zmień konto** starts a fresh sign-in,
  **Użyj istniejącej sesji** adopts a CLI login, and **Odłącz** removes the stored
  session.
- **DeepSeek / OpenAI Admin / Anthropic Admin**: store the API key (admin key for
  OpenAI/Anthropic cost reports) in Settings or via environment variables.

## Troubleshooting

- `aium-ctl diagnose` shows secret backend, D-Bus state, provider auth/connection
  status, snapshot source and last update time; secrets are never printed.
- If the Plasma applet shows no data, run `aium-ctl snapshot --json` in a terminal and
  verify `aium-daemon` is running (`systemctl --user status ai-usage-monitor-daemon`).
- The Antigravity CLI must be runnable in the user session (`agy usage --json` works).
- To reset notification deduplication, remove the `notifications` table from the
  history DB or wait for the next reset period; settings are stored in the config file.


## First start

On the first launch after installation the setup wizard opens automatically. It detects
existing CLI logins (OpenCode, Antigravity `agy`, Codex, Claude Code), lets you choose
services, install missing components with one click, test connections and fill optional
subscription details. You can reopen it anytime with `aium-app --wizard` or the ✨ button.
Remote Hermes uses a server URL you enter and browser sign-in (PKCE); tokens stay in KWallet.