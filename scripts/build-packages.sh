#!/usr/bin/env bash
# Build every package format whose packaging tools are installed:
#   DEB  - cpack -G DEB (needs dpkg-deb)
#   RPM  - cpack -G RPM (needs rpmbuild)
#   TGZ  - cpack -G TGZ (needs cpack only)
#   Arch - packaging/arch/PKGBUILD -> makepkg (needs makepkg + git)
#
# Formats whose tools are missing are reported explicitly instead of being
# skipped silently. Use --strict to turn missing tools into a failure.
set -euo pipefail

cd "$(dirname "$0")/.."
BUILD_DIR="${BUILD_DIR:-build}"
DRY_RUN=0
STRICT=0
SKIP_TESTS=0

usage() {
  cat <<'EOF'
usage: scripts/build-packages.sh [--dry-run] [--strict] [--skip-tests]

  --dry-run     only report which formats would be built and which tools are missing
  --strict      exit non-zero when any format is skipped due to missing tools
  --skip-tests  build without running ctest first
  CMAKE_ARGS    extra arguments passed to the initial cmake configure
EOF
}

for arg in "$@"; do
  case "$arg" in
    --dry-run) DRY_RUN=1 ;;
    --strict) STRICT=1 ;;
    --skip-tests) SKIP_TESTS=1 ;;
    -h|--help) usage; exit 0 ;;
    *) echo "error: unknown argument: $arg" >&2; usage >&2; exit 2 ;;
  esac
done

VERSION=$(sed -n 's/^project(AIUsageMonitor VERSION \([0-9][0-9.]*\).*/\1/p' CMakeLists.txt | head -n1)
if [ -z "$VERSION" ]; then
  echo "error: could not read project version from CMakeLists.txt" >&2
  exit 1
fi

for tool in cmake ninja ctest; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "error: required build tool not found: $tool" >&2
    exit 1
  fi
done

BUILT=()
SKIPPED=()
TMP_DIR=""
cleanup() {
  if [ -n "$TMP_DIR" ]; then rm -rf "$TMP_DIR"; fi
}
trap cleanup EXIT

missing_note() { # format, missing tools, hint
  echo "[skip] $1 not built: missing tool(s): $2 ($3)" >&2
  SKIPPED+=("$1 (missing $2)")
}

if [ "$DRY_RUN" = 0 ]; then
  EXTRA_CMAKE_ARGS=()
  if [ -n "${CMAKE_ARGS:-}" ]; then
    # shellcheck disable=SC2206
    EXTRA_CMAKE_ARGS=(${CMAKE_ARGS})
  fi
  cmake -S . -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release "${EXTRA_CMAKE_ARGS[@]}"
  cmake --build "$BUILD_DIR"
  if [ "$SKIP_TESTS" = 0 ]; then
    ctest --test-dir "$BUILD_DIR" --output-on-failure
  fi
fi
if [ "$DRY_RUN" = 1 ]; then
  BUILD_DIR_ABS=$(cd "$BUILD_DIR" 2>/dev/null && pwd || printf '%s' "$PWD/$BUILD_DIR")
else
  mkdir -p "$BUILD_DIR"
  BUILD_DIR_ABS=$(cd "$BUILD_DIR" && pwd)
fi

# --- DEB -------------------------------------------------------------------
if command -v cpack >/dev/null 2>&1 && command -v dpkg-deb >/dev/null 2>&1; then
  if [ "$DRY_RUN" = 1 ]; then
    echo "[dry-run] cpack -G DEB"
  else
    (cd "$BUILD_DIR" && cpack -G DEB)
  fi
  BUILT+=("DEB")
else
  missing=""
  command -v cpack >/dev/null 2>&1 || missing="cpack"
  command -v dpkg-deb >/dev/null 2>&1 || missing="${missing:+$missing, }dpkg-deb"
  missing_note "DEB" "$missing" "install dpkg-dev / cmake"
fi

# --- RPM -------------------------------------------------------------------
if command -v cpack >/dev/null 2>&1 && command -v rpmbuild >/dev/null 2>&1; then
  if [ "$DRY_RUN" = 1 ]; then
    echo "[dry-run] cpack -G RPM"
  else
    (cd "$BUILD_DIR" && cpack -G RPM)
  fi
  BUILT+=("RPM")
else
  missing=""
  command -v cpack >/dev/null 2>&1 || missing="cpack"
  command -v rpmbuild >/dev/null 2>&1 || missing="${missing:+$missing, }rpmbuild"
  missing_note "RPM" "$missing" "install rpm / rpm-build"
fi

# --- TGZ -------------------------------------------------------------------
if command -v cpack >/dev/null 2>&1; then
  if [ "$DRY_RUN" = 1 ]; then
    echo "[dry-run] cpack -G TGZ"
  else
    (cd "$BUILD_DIR" && cpack -G TGZ)
  fi
  BUILT+=("TGZ")
else
  missing_note "TGZ" "cpack" "install cmake"
fi

# --- Arch (.pkg.tar.zst) ---------------------------------------------------
if command -v makepkg >/dev/null 2>&1 && command -v git >/dev/null 2>&1; then
  if [ "$DRY_RUN" = 1 ]; then
    echo "[dry-run] makepkg packaging/arch/PKGBUILD -> $BUILD_DIR_ABS/ai-usage-monitor-$VERSION-1-x86_64.pkg.tar.zst"
  else
    TMP_DIR=$(mktemp -d)
    SRC_TAR="$TMP_DIR/ai-usage-monitor-$VERSION-src.tar"
    python3 scripts/make-source-tarball.py HEAD "$SRC_TAR" >/dev/null
    expected=$(sed -n "s/^sha256sums=('\\([0-9a-f]\\{64\\}\\)').*/\\1/p" packaging/arch/PKGBUILD)
    actual=$(sha256sum "$SRC_TAR" | cut -d' ' -f1)
    if [ -z "$expected" ] || [ "$expected" != "$actual" ]; then
      echo "error: PKGBUILD sha256sums ($expected) does not match source tarball ($actual); run scripts/update-pkgbuild-checksum.sh and commit" >&2
      exit 1
    fi
    cp packaging/arch/PKGBUILD "$TMP_DIR/PKGBUILD"
    (cd "$TMP_DIR" && PKGDEST="$BUILD_DIR_ABS" makepkg --nodeps --noconfirm)
  fi
  BUILT+=("Arch")
else
  missing=""
  command -v makepkg >/dev/null 2>&1 || missing="makepkg"
  command -v git >/dev/null 2>&1 || missing="${missing:+$missing, }git"
  missing_note "Arch" "$missing" "install base-devel"
fi

if [ "$DRY_RUN" = 1 ]; then
  echo "Summary (dry-run): would build: ${BUILT[*]:-none}"
else
  echo "Summary: built: ${BUILT[*]:-none}"
fi
if [ "${#SKIPPED[@]}" -gt 0 ]; then
  echo "Skipped formats:"
  for item in "${SKIPPED[@]}"; do
    echo "  - $item"
  done
  if [ "$STRICT" = 1 ]; then
    echo "error: --strict: ${#SKIPPED[@]} format(s) skipped because of missing tools" >&2
    exit 1
  fi
fi

if [ "$DRY_RUN" = 0 ]; then
  ls -la "$BUILD_DIR"/*.deb "$BUILD_DIR"/*.rpm "$BUILD_DIR"/*.tar.gz "$BUILD_DIR"/*.pkg.tar.zst 2>/dev/null || true
fi
