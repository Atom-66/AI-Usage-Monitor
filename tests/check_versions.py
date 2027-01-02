#!/usr/bin/env python3
"""Verify that every packaged component, public page and doc shares one version.

Documentation files (README, INSTALL, ARCHITECTURE, PROVIDER_INTEGRATION) may not
carry stale release versions; docs/INSTALL.* must reference the current version.
Historical entries in CHANGELOG.md are exempt, and a small allowlist covers external
tool/protocol versions documented verbatim. A built-in self-test proves that a stale
documentation version or a missing INSTALL version fails the check.
"""
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

# Match dotted 3-part versions, including a leading "v", but not IPv4 addresses
# (127.0.0.1) or longer numeric dotted runs.
VERSION_RE = re.compile(r"(?<![0-9.])([0-9]+\.[0-9]+\.[0-9]+)(?![0-9.])")

DOC_FILES = (
    "README.md",
    "README.pl.md",
    "docs/ARCHITECTURE.md",
    "docs/INSTALL.md",
    "docs/INSTALL.pl.md",
    "docs/PROVIDER_INTEGRATION.md",
    "docs/PROVIDER_INTEGRATION.pl.md",
)
INSTALL_DOCS = ("docs/INSTALL.md", "docs/INSTALL.pl.md")
# External tool/protocol versions documented verbatim; never project releases.
EXTERNAL_DOC_VERSIONS = frozenset({"2.1.0"})


def find_versions(text):
    return sorted(set(VERSION_RE.findall(text)))


def check_root(root):
    errors = []

    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    m = re.search(r"project\(AIUsageMonitor VERSION ([0-9]+\.[0-9]+\.[0-9]+)", cmake)
    version = m.group(1) if m else ""
    if not version:
        errors.append("CMakeLists.txt project version not found")
        return version, errors

    def check(label, actual):
        if actual != version:
            errors.append(f"{label} is {actual!r}, expected {version!r}")

    meta = json.loads((root / "plasma-applet/package/metadata.json").read_text(encoding="utf-8"))
    check("Plasma applet metadata KPlugin.Version", meta.get("KPlugin", {}).get("Version"))

    pkgbuild_path = root / "packaging/arch/PKGBUILD"
    # The release source tarball intentionally excludes PKGBUILD (it stores the
    # tarball's own SHA-256), so package builds from that tarball skip its checks.
    pkgbuild = pkgbuild_path.read_text(encoding="utf-8") if pkgbuild_path.is_file() else ""
    if pkgbuild:
        m = re.search(r"^pkgver=([0-9]+\.[0-9]+\.[0-9]+)", pkgbuild, re.M)
        check("Arch PKGBUILD pkgver", m.group(1) if m else None)
        if re.search(r"^sha256sums=\(.*SKIP", pkgbuild, re.M):
            errors.append("Arch PKGBUILD sha256sums must not use SKIP")
        elif not re.search(r"^sha256sums=\('[0-9a-f]{64}'\)$", pkgbuild, re.M):
            errors.append("Arch PKGBUILD sha256sums must contain one pinned 64-hex SHA-256")
        m = re.search(r"^arch=\(([^)]*)\)", pkgbuild, re.M)
        archs = re.findall(r"'([^']+)'", m.group(1)) if m else []
        if archs != ["x86_64"]:
            errors.append(f"Arch PKGBUILD arch must be ('x86_64'), got {archs}")
        if "$pkgname-$pkgver-src.tar" not in pkgbuild or "/releases/download/v$pkgver/" not in pkgbuild:
            errors.append(
                "Arch PKGBUILD source must point at the release source tarball "
                "($url/releases/download/v$pkgver/$pkgname-$pkgver-src.tar)"
            )

    spec = (root / "packaging/fedora/ai-usage-monitor.spec").read_text(encoding="utf-8")
    m = re.search(r"^Version:\s*([0-9]+\.[0-9]+\.[0-9]+)", spec, re.M)
    check("Fedora spec Version", m.group(1) if m else None)

    changelog = (root / "CHANGELOG.md").read_text(encoding="utf-8")
    m = re.search(r"^##\s+([0-9]+\.[0-9]+\.[0-9]+)", changelog, re.M)
    check("CHANGELOG latest version", m.group(1) if m else None)

    for page in ("website/index.html", "website/pl/index.html"):
        text = (root / page).read_text(encoding="utf-8")
        versions = find_versions(text)
        if versions != [version]:
            errors.append(f"{page} versions are {versions}, expected [{version!r}]")

    for rel in DOC_FILES:
        path = root / rel
        if not path.is_file():
            errors.append(f"documentation file missing: {rel}")
            continue
        versions = find_versions(path.read_text(encoding="utf-8"))
        stale = sorted({
            v for v in versions if v != version and v not in EXTERNAL_DOC_VERSIONS
        })
        if stale:
            errors.append(
                f"{rel} contains version(s) {stale}, expected only {version!r}"
            )

    for rel in INSTALL_DOCS:
        path = root / rel
        if not path.is_file():
            continue
        if version not in find_versions(path.read_text(encoding="utf-8")):
            errors.append(f"{rel} must reference the current version {version!r}")

    return version, errors


FIXTURE_FILES = {
    "CMakeLists.txt": "project(AIUsageMonitor VERSION 1.2.3 LANGUAGES CXX)\n",
    "plasma-applet/package/metadata.json": json.dumps({"KPlugin": {"Version": "1.2.3"}}) + "\n",
    "packaging/arch/PKGBUILD": (
        "pkgver=1.2.3\n"
        "arch=('x86_64')\n"
        "source=(\"$pkgname-$pkgver-src.tar::$url/releases/download/v$pkgver/$pkgname-$pkgver-src.tar\")\n"
        "sha256sums=('" + "a" * 64 + "')\n"
    ),
    "packaging/fedora/ai-usage-monitor.spec": "Version: 1.2.3\n",
    "CHANGELOG.md": "## 1.2.3\n- current\n\n## 0.1.0\n- historical\n",
    "website/index.html": "<span>Download v1.2.3</span>\n",
    "website/pl/index.html": "<span>Pobierz v1.2.3</span>\n",
    "README.md": "# AI Usage Monitor\n",
    "README.pl.md": "# Monitor AI Usage\n",
    "docs/INSTALL.md": "sudo apt install ./ai-usage-monitor_1.2.3_amd64.deb\n",
    "docs/INSTALL.pl.md": "sudo apt install ./ai-usage-monitor_1.2.3_amd64.deb\n",
    "docs/PROVIDER_INTEGRATION.md": "User-Agent: claude-code/2.1.0\nIPv4: 127.0.0.1\n",
    "docs/PROVIDER_INTEGRATION.pl.md": "# Analiza integracji\n",
    "docs/ARCHITECTURE.md": "Qt 6.8; localhost 127.0.0.1\n",
}


def run_checker(script, root):
    return subprocess.run(
        [sys.executable, str(script), str(root), "--no-self-test"],
        capture_output=True,
        text=True,
        timeout=60,
    )


def self_test(script):
    failures = []
    with tempfile.TemporaryDirectory(prefix="aium-versions-selftest-") as td:
        root = Path(td)
        for rel, content in FIXTURE_FILES.items():
            path = root / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(content, encoding="utf-8")

        baseline = run_checker(script, root)
        if baseline.returncode != 0:
            return [f"self-test baseline failed: {baseline.stdout.strip()} {baseline.stderr.strip()}"]

        def expect_failure(rel, text, needle, label):
            path = root / rel
            original = path.read_text(encoding="utf-8")
            path.write_text(text, encoding="utf-8")
            try:
                result = run_checker(script, root)
                if result.returncode == 0:
                    failures.append(f"self-test: {label} did not fail the check")
                elif needle not in result.stdout:
                    failures.append(
                        f"self-test: {label} failed without reporting {needle!r}: {result.stdout.strip()}"
                    )
            finally:
                path.write_text(original, encoding="utf-8")

        stale_install = FIXTURE_FILES["docs/INSTALL.md"].replace("1.2.3", "0.2.0")
        expect_failure("docs/INSTALL.md", stale_install, "docs/INSTALL.md",
                       "stale INSTALL version")
        missing_install = FIXTURE_FILES["docs/INSTALL.pl.md"].replace("1.2.3", "wersja")
        expect_failure("docs/INSTALL.pl.md", missing_install, "docs/INSTALL.pl.md",
                       "missing INSTALL version")
        expect_failure("README.md", "# AI Usage Monitor\n\n## Verified integrations (v0.2.0)\n",
                       "README.md", "stale README heading")
        expect_failure("docs/ARCHITECTURE.md", "Qt 6.8\nOld status 0.1.0\n",
                       "docs/ARCHITECTURE.md", "stale docs version")
        expect_failure("website/index.html", "<span>Download v0.1.0</span>\n",
                       "website/index.html", "stale website version")
        pkg = FIXTURE_FILES["packaging/arch/PKGBUILD"]
        expect_failure("packaging/arch/PKGBUILD", pkg.replace("sha256sums=('" + "a" * 64 + "')", "sha256sums=('SKIP')"),
                       "SKIP", "PKGBUILD sha256sums SKIP")
        expect_failure("packaging/arch/PKGBUILD", pkg.replace("'x86_64'", "'x86_64' 'aarch64'"),
                       "arch must be", "PKGBUILD unbuilt aarch64 arch")
        expect_failure("packaging/arch/PKGBUILD", pkg.replace("a" * 64, "abc123"),
                       "PKGBUILD sha256sums", "PKGBUILD malformed checksum")
    return failures


def main(argv):
    args = [a for a in argv[1:] if a != "--no-self-test"]
    root = Path(args[0] if args else ".")
    version, errors = check_root(root)
    if "--no-self-test" not in argv and not errors:
        errors.extend(self_test(Path(__file__).resolve()))
    if errors:
        print("Version consistency checks failed:")
        for e in errors:
            print(" -", e)
        return 1
    print(f"Version consistency checks passed ({version})")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
