# Installation

## Packages

Release assets include:

- `ai-usage-monitor_<version>_<arch>.deb` — Debian / Ubuntu / Linux Mint
- `ai-usage-monitor-<version>.*.rpm` — Fedora / openSUSE / RHEL-family
- `ai-usage-monitor-<version>-Linux.tar.gz` — generic binary archive

Arch Linux / Garuda Linux: one command, no manual download or clone (the script
installs build dependencies with pacman, fetches the source into a temporary directory,
builds, runs tests, installs to `/usr`, enables the user service and records an uninstall
manifest):

```bash
curl -fsSL https://raw.githubusercontent.com/Atom-66/AI-Usage-Monitor/main/install-garuda.sh | bash
```

Uninstall later (keeps config/history by default):

```bash
curl -fsSL https://raw.githubusercontent.com/Atom-66/AI-Usage-Monitor/main/install-garuda.sh | bash -s -- --uninstall
# or also delete config, history and cache:
curl -fsSL https://raw.githubusercontent.com/Atom-66/AI-Usage-Monitor/main/install-garuda.sh | bash -s -- --uninstall --purge
```

The installer also saves a copy at `/usr/share/ai-usage-monitor/install-garuda.sh`, so
`bash /usr/share/ai-usage-monitor/install-garuda.sh --uninstall` works as well.

Alternatively build an Arch package with `cp packaging/arch/PKGBUILD . && makepkg -si` (after `sudo pacman -S --needed base-devel cmake ninja qt6-base qt6-declarative qt6-svg`). Fedora: use
`packaging/fedora/ai-usage-monitor.spec` (`rpmbuild -ba` or `fedpkg`). Debian/Ubuntu
source package metadata is in `packaging/debian/`; the binary `.deb` can also be
produced with `scripts/build-packages.sh` (`cpack -G DEB`).

### Debian / Ubuntu

```bash
sudo apt install ./ai-usage-monitor_0.1.0_amd64.deb
```

Runtime dependencies: Qt 6 (Core, DBus, Gui, Network, Qml, Quick, QuickControls2, Sql,
Svg, Widgets), SQLite Qt driver. Recommended: `kwallet6` (secure key storage) and
`plasma-workspace` (Plasma 6 applet).

### Fedora

```bash
sudo dnf install ./ai-usage-monitor-0.1.0-1.*.rpm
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
5. The applet reads snapshots via `aium-ctl snapshot --json`, which queries the daemon
   through session D-Bus and falls back to the cached snapshot file. It does not talk
   to provider APIs directly.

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
aium-ctl snapshot --json     # current snapshot (daemon, cache, or direct)
aium-ctl snapshot --direct   # bypass daemon/cache and fetch now
aium-ctl refresh             # trigger refresh via daemon (or direct fallback)
aium-ctl diagnose            # diagnostics (never prints secrets)
aium-ctl history 30          # history/statistics JSON
aium-ctl export 30 out.json  # export history
aium-ctl providers           # provider types and capabilities
```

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
