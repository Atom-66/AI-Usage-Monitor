#!/usr/bin/env bash
# Simple installer/uninstaller for AI Usage Monitor on Garuda Linux / Arch Linux.
# Usage:
#   bash install-garuda.sh              # install (dependencies, build, /usr, user service)
#   bash install-garuda.sh --uninstall  # remove installed files, keep user config/history
#   bash install-garuda.sh --uninstall --purge  # also remove config, history and cache
# Options: -y/--yes (no confirmation prompts), -h/--help
set -euo pipefail

REPO_URL="https://github.com/Atom-66/AI-Usage-Monitor.git"
SCRIPT_URL="https://raw.githubusercontent.com/Atom-66/AI-Usage-Monitor/main/install-garuda.sh"
PREFIX="${AIUM_PREFIX:-/usr}"
MANIFEST_DIR="${AIUM_MANIFEST_DIR:-/var/lib/ai-usage-monitor}"
MANIFEST="$MANIFEST_DIR/files.txt"
PROGRAM_COPY="$PREFIX/share/ai-usage-monitor/install-garuda.sh"
MODE="install"
PURGE=0
ASSUME_YES=0
WORK=""

usage() {
  cat <<'EOF'
AI Usage Monitor installer for Garuda Linux / Arch Linux

Usage:
  bash install-garuda.sh [options]

Options:
  --uninstall     Uninstall AI Usage Monitor (installed files + user service).
                  User config, history and cache are kept.
  --purge         With --uninstall: also delete user config, history and cache.
  -y, --yes       Do not ask for confirmation.
  -h, --help      Show this help.

Quick one-line usage (no manual download or clone needed):
  curl -fsSL https://raw.githubusercontent.com/Atom-66/AI-Usage-Monitor/main/install-garuda.sh | bash
  curl -fsSL https://raw.githubusercontent.com/Atom-66/AI-Usage-Monitor/main/install-garuda.sh | bash -s -- --uninstall
  curl -fsSL https://raw.githubusercontent.com/Atom-66/AI-Usage-Monitor/main/install-garuda.sh | bash -s -- --uninstall --purge

What install does:
  1. Installs missing build/runtime packages with pacman:
     base-devel cmake ninja qt6-base qt6-declarative qt6-svg
  2. Builds AI Usage Monitor and runs its unit tests.
  3. Installs to /usr (binaries, Plasma 6 applet, desktop file, icon, D-Bus
     service, systemd user unit) and records a file manifest in
     /var/lib/ai-usage-monitor/files.txt.
  4. Enables the user service ai-usage-monitor-daemon.service.

The script saves a copy to /usr/share/ai-usage-monitor/install-garuda.sh so you
can also uninstall later with:
  bash /usr/share/ai-usage-monitor/install-garuda.sh --uninstall
EOF
}

log() { printf '\033[1;36m==>\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33mWarning:\033[0m %s\n' "$*" >&2; }
die() { printf '\033[1;31mError:\033[0m %s\n' "$*" >&2; exit 1; }

remove_file() {
  local target="$1"
  if [[ -w "$(dirname "$target")" ]]; then
    rm -f -- "$target"
  else
    $SUDO rm -f -- "$target"
  fi
}

remove_dir() {
  local target="$1"
  if [[ "$target" == "/" || -z "$target" ]]; then
    return 0
  fi
  if [[ -w "$(dirname "$target")" ]]; then
    rmdir "$target" >/dev/null 2>&1 || true
  else
    $SUDO rmdir "$target" >/dev/null 2>&1 || true
  fi
}

confirm() {
  # When piped (`curl ... | bash`) stdin is the script itself, so never read it.
  if [[ "$ASSUME_YES" -eq 1 || ! -t 0 ]]; then
    return 0
  fi
  local answer
  read -r -p "$1 [y/N] " answer || return 1
  [[ "${answer,,}" == "y" || "${answer,,}" == "yes" ]]
}

cleanup() {
  if [[ -n "$WORK" && -d "$WORK" ]]; then
    rm -rf "$WORK"
  fi
}
trap cleanup EXIT

while [[ $# -gt 0 ]]; do
  case "$1" in
    --uninstall) MODE="uninstall" ;;
    --purge) PURGE=1 ;;
    -y|--yes) ASSUME_YES=1 ;;
    -h|--help) usage; exit 0 ;;
    *) die "Unknown option: $1 (use --help)" ;;
  esac
  shift
done

SUDO=""
if [[ "${EUID:-$(id -u)}" -eq 0 ]]; then
  SUDO=""
else
  command -v sudo >/dev/null 2>&1 || die "sudo is required"
  SUDO="sudo"
fi

is_arch() {
  command -v pacman >/dev/null 2>&1
}

install_deps() {
  is_arch || die "This installer is for Arch-based distributions (Garuda/Arch). Use CMake manually on other distros."
  local missing=()
  if ! pacman -Qg base-devel >/dev/null 2>&1; then
    missing+=("base-devel")
  fi
  local pkg
  for pkg in cmake ninja qt6-base qt6-declarative qt6-svg; do
    if ! pacman -Q "$pkg" >/dev/null 2>&1; then
      missing+=("$pkg")
    fi
  done
  if [[ ${#missing[@]} -gt 0 ]]; then
    log "Installing missing packages: ${missing[*]}"
    $SUDO pacman -S --needed --noconfirm "${missing[@]}"
  else
    log "All required packages are already installed"
  fi
}

prepare_source() {
  local script_dir self_dir
  self_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" 2>/dev/null && pwd || true)"
  WORK="$(mktemp -d "${TMPDIR:-/tmp}/aium-install.XXXXXX")"
  if [[ -n "$self_dir" && -f "$self_dir/CMakeLists.txt" ]] && grep -q "project(AIUsageMonitor" "$self_dir/CMakeLists.txt" 2>/dev/null; then
    SRC="$self_dir"
    log "Using local source tree: $SRC"
  else
    command -v git >/dev/null 2>&1 || die "git is required to download the source"
    log "Cloning $REPO_URL"
    git clone --depth 1 "$REPO_URL" "$WORK/src"
    SRC="$WORK/src"
  fi
  BUILD="$WORK/build"
}

do_install() {
  is_arch || die "This installer is for Arch-based distributions (Garuda/Arch). Use CMake manually on other distros."
  [[ "$PURGE" -eq 0 ]] || warn "--purge is only used with --uninstall; ignoring"
  prepare_source

  log "Installing build dependencies"
  install_deps

  log "Configuring build"
  cmake -S "$SRC" -B "$BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$PREFIX"

  log "Building AI Usage Monitor"
  cmake --build "$BUILD"

  log "Running tests"
  ctest --test-dir "$BUILD" --output-on-failure

  confirm "Install AI Usage Monitor to $PREFIX?" || { log "Cancelled"; exit 0; }

  log "Installing files to $PREFIX"
  expected_version="$(sed -n 's/^project(AIUsageMonitor VERSION \([0-9][0-9.]*\).*/\1/p' "$SRC/CMakeLists.txt" | head -1)"
  # Replace the whole Plasma applet package so removed/renamed QML files never linger from an older version.
  if [[ -d "$PREFIX/share/plasma/plasmoids/io.github.atom66.aiusagemonitor" ]]; then
    $SUDO rm -rf -- "$PREFIX/share/plasma/plasmoids/io.github.atom66.aiusagemonitor"
  fi
  $SUDO cmake --install "$BUILD" --prefix "$PREFIX"

  $SUDO install -d "$MANIFEST_DIR"
  $SUDO install -d "$(dirname "$PROGRAM_COPY")"
  # cmake --install ran as root, so install_manifest.txt may be root-owned and
  # must not be appended to as the normal user. Build the manifest in $WORK.
  local combined_manifest="$WORK/aium-manifest.txt"
  $SUDO cat "$BUILD/install_manifest.txt" > "$combined_manifest"
  if [[ -n "${BASH_SOURCE[0]:-}" && -f "${BASH_SOURCE[0]}" ]]; then
    $SUDO install -m755 "${BASH_SOURCE[0]}" "$PROGRAM_COPY"
    printf '%s\n' "$PROGRAM_COPY" >> "$combined_manifest"
  elif command -v curl >/dev/null 2>&1; then
    if curl -fsSL "$SCRIPT_URL" | $SUDO tee "$PROGRAM_COPY" >/dev/null; then
      $SUDO chmod 755 "$PROGRAM_COPY"
      printf '%s\n' "$PROGRAM_COPY" >> "$combined_manifest"
    else
      warn "Could not save the uninstall helper; uninstall later with the same curl command and --uninstall"
    fi
  else
    warn "curl not found; uninstall helper not saved (use the curl one-liner with --uninstall later)"
  fi
  $SUDO install -m644 "$combined_manifest" "$MANIFEST"
  $SUDO test -s "$MANIFEST" || die "Failed to write install manifest: $MANIFEST"
  log "Saved file manifest: $MANIFEST"

  # Verify every installed component reports the same version as the source being installed.
  installed_app_version="$("$PREFIX/bin/aium-ctl" version 2>/dev/null || true)"
  applet_metadata="$PREFIX/share/plasma/plasmoids/io.github.atom66.aiusagemonitor/metadata.json"
  installed_applet_version="$(grep -o '"Version"[[:space:]]*:[[:space:]]*"[^"]*"' "$applet_metadata" 2>/dev/null | head -1 | sed 's/.*"\([^"]*\)"$/\1/' || true)"
  if [[ -n "$expected_version" ]]; then
    if [[ "$installed_app_version" != "$expected_version" ]]; then
      die "Version mismatch: installed aium-ctl reports '$installed_app_version', expected '$expected_version'"
    fi
    if [[ "$installed_applet_version" != "$expected_version" ]]; then
      die "Version mismatch: installed Plasma applet metadata reports '$installed_applet_version', expected '$expected_version'"
    fi
    log "Verified installed app and Plasma applet versions: $expected_version"
  fi

  if command -v systemctl >/dev/null 2>&1 && [[ "$PREFIX" == "/usr" ]]; then
    systemctl --user daemon-reload >/dev/null 2>&1 || true
    if systemctl --user enable --now ai-usage-monitor-daemon.service >/dev/null 2>&1 \
       && systemctl --user restart ai-usage-monitor-daemon.service >/dev/null 2>&1; then
      log "Enabled and restarted user service ai-usage-monitor-daemon.service"
      daemon_version=""
      for _ in 1 2 3 4 5 6; do
        sleep 0.4
        daemon_snapshot="$("$PREFIX/bin/aium-ctl" snapshot --json 2>/dev/null || true)"
        daemon_version="$(printf '%s' "$daemon_snapshot" | grep -o '"version"[[:space:]]*:[[:space:]]*"[^"]*"' | head -1 | sed 's/.*"\([^"]*\)"$/\1/' || true)"
        [[ "$daemon_version" == "$expected_version" ]] && break
      done
      if [[ -n "$expected_version" && "$daemon_version" != "$expected_version" ]]; then
        die "Running daemon still reports version '${daemon_version:-unknown}', expected '$expected_version'. Run: systemctl --user restart ai-usage-monitor-daemon.service"
      fi
      log "Verified running daemon version: ${daemon_version:-$expected_version}"
    else
      warn "Could not enable/restart the user service automatically; run: systemctl --user enable --now ai-usage-monitor-daemon.service && systemctl --user restart ai-usage-monitor-daemon.service"
    fi
  fi

  if command -v kbuildsycoca6 >/dev/null 2>&1; then
    kbuildsycoca6 --noincremental >/dev/null 2>&1 || true
  fi

  # Force Plasma to reload the updated applet rather than keeping the previous QML in memory/cache.
  rm -rf "${XDG_CACHE_HOME:-$HOME/.cache}/plasmashell/qmlcache" 2>/dev/null || true
  if command -v systemctl >/dev/null 2>&1 && systemctl --user is-active --quiet plasma-plasmashell.service 2>/dev/null; then
    if systemctl --user restart plasma-plasmashell.service >/dev/null 2>&1; then
      log "Restarted plasma-plasmashell.service to load the updated applet"
      shell_restarted=1
    else
      warn "Could not restart plasma-plasmashell.service automatically; run: systemctl --user restart plasma-plasmashell.service"
      shell_restarted=0
    fi
  else
    shell_restarted=0
  fi

  cat <<EOF

$(log "Installed successfully")

1. Plasma applet: $(if [[ "${shell_restarted:-0}" == "1" ]]; then echo "Plasma Shell was restarted so the new applet version is already active."; else echo "Restart Plasma Shell to reload the applet: systemctl --user restart plasma-plasmashell.service"; fi)
2. Add the panel widget: right-click panel -> Enter Edit Mode -> Add Widgets -> "AI Usage Monitor"
   (if it is not listed, run: systemctl --user restart plasma-plasmashell.service)
3. Or start the standalone tray app: aium-app --wizard
4. Configure API keys in Settings -> Integrations (stored in KWallet).
5. Uninstall later with:
   bash "$PROGRAM_COPY" --uninstall
   (add --purge to also delete config, history and cache)
EOF
}

do_uninstall() {
  if [[ ! -f "$MANIFEST" ]]; then
    die "Manifest not found: $MANIFEST. Was AI Usage Monitor installed with this script?"
  fi
  confirm "Uninstall AI Usage Monitor (files listed in $MANIFEST)?" || { log "Cancelled"; exit 0; }

  if command -v systemctl >/dev/null 2>&1 && [[ "$PREFIX" == "/usr" ]]; then
    log "Stopping and disabling user service"
    systemctl --user disable --now ai-usage-monitor-daemon.service >/dev/null 2>&1 || true
    systemctl --user daemon-reload >/dev/null 2>&1 || true
  fi
  pkill -x aium-app >/dev/null 2>&1 || true
  pkill -x aium-daemon >/dev/null 2>&1 || true

  log "Removing installed files"
  local dirs=() path dir
  while IFS= read -r path; do
    [[ -z "$path" ]] && continue
    case "$path" in
      "$PREFIX"/*) ;;
      *) warn "Skipping unexpected path outside $PREFIX: $path"; continue ;;
    esac
    remove_file "$path"
    dir="$(dirname "$path")"
    for _ in 1 2 3 4; do
      [[ "$dir" == "$PREFIX" || "$dir" == "/" ]] && break
      dirs+=("$dir")
      dir="$(dirname "$dir")"
    done
  done < "$MANIFEST"

  if [[ ${#dirs[@]} -gt 0 ]]; then
    printf '%s\n' "${dirs[@]}" | sort -ru | while IFS= read -r d; do
      remove_dir "$d"
    done
  fi

  remove_file "$MANIFEST"
  remove_dir "$MANIFEST_DIR"

  if [[ "$PURGE" -eq 1 ]]; then
    log "Removing user config, history and cache"
    rm -rf -- "${HOME}/.config/ai-usage-monitor" \
              "${HOME}/.local/share/ai-usage-monitor" \
              "${HOME}/.cache/ai-usage-monitor" \
              "${HOME}/.config/autostart/ai-usage-monitor.desktop"
    log "Purged user data"
  else
    log "Kept user config/history/cache in ~/.config, ~/.local/share and ~/.cache (use --purge to remove)"
  fi

  if command -v kbuildsycoca6 >/dev/null 2>&1; then
    kbuildsycoca6 --noincremental >/dev/null 2>&1 || true
  fi
  rm -rf "${XDG_CACHE_HOME:-$HOME/.cache}/plasmashell/qmlcache" 2>/dev/null || true
  if command -v systemctl >/dev/null 2>&1 && systemctl --user is-active --quiet plasma-plasmashell.service 2>/dev/null; then
    systemctl --user restart plasma-plasmashell.service >/dev/null 2>&1 || true
    log "Restarted plasma-plasmashell.service"
  fi
  cat <<EOF

$(log "Uninstalled AI Usage Monitor")
If Plasma Shell is still running, restart it to remove the widget: systemctl --user restart plasma-plasmashell.service
EOF
}

case "$MODE" in
  install) do_install ;;
  uninstall) do_uninstall ;;
esac
