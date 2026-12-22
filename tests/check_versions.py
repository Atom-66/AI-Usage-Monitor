#!/usr/bin/env python3
"""Verify that every packaged component and public page shares one version."""
import json
import re
import sys
from pathlib import Path

root = Path(sys.argv[1] if len(sys.argv) > 1 else ".")
errors = []

cmake = (root / "CMakeLists.txt").read_text()
m = re.search(r"project\(AIUsageMonitor VERSION ([0-9]+\.[0-9]+\.[0-9]+)", cmake)
version = m.group(1) if m else ""
if not version:
    errors.append("CMakeLists.txt project version not found")

def check(label, actual):
    if actual != version:
        errors.append(f"{label} is {actual!r}, expected {version!r}")

meta = json.loads((root / "plasma-applet/package/metadata.json").read_text())
check("Plasma applet metadata KPlugin.Version", meta.get("KPlugin", {}).get("Version"))

pkgbuild = (root / "packaging/arch/PKGBUILD").read_text()
m = re.search(r"^pkgver=([0-9]+\.[0-9]+\.[0-9]+)", pkgbuild, re.M)
check("Arch PKGBUILD pkgver", m.group(1) if m else None)

spec = (root / "packaging/fedora/ai-usage-monitor.spec").read_text()
m = re.search(r"^Version:\s*([0-9]+\.[0-9]+\.[0-9]+)", spec, re.M)
check("Fedora spec Version", m.group(1) if m else None)

changelog = (root / "CHANGELOG.md").read_text()
m = re.search(r"^##\s+([0-9]+\.[0-9]+\.[0-9]+)", changelog, re.M)
check("CHANGELOG latest version", m.group(1) if m else None)

for page in ("website/index.html", "website/pl/index.html"):
    text = (root / page).read_text()
    versions = sorted(set(re.findall(r"\b[0-9]+\.[0-9]+\.[0-9]+\b", text)))
    if versions != [version]:
        errors.append(f"{page} versions are {versions}, expected [{version!r}]")

if errors:
    print("Version consistency checks failed:")
    for e in errors:
        print(" -", e)
    sys.exit(1)
print(f"Version consistency checks passed ({version})")
