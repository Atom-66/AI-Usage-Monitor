#!/bin/sh
# Build DEB, RPM and TGZ packages from a clean build directory.
set -eu
cd "$(dirname "$0")/.."
BUILD_DIR="${BUILD_DIR:-build}"
cmake -S . -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR"
ctest --test-dir "$BUILD_DIR" --output-on-failure
(cd "$BUILD_DIR" && cpack -G DEB && cpack -G TGZ && { command -v rpmbuild >/dev/null && cpack -G RPM || echo "rpmbuild not installed; skipping RPM"; })
ls -la "$BUILD_DIR"/*.deb "$BUILD_DIR"/*.tar.gz 2>/dev/null || true
