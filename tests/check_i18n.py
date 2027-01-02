#!/usr/bin/env python3
import json, sys
from pathlib import Path
root = Path(sys.argv[1] if len(sys.argv) > 1 else ".")
en = json.loads((root / "i18n/en.json").read_text())
pl = json.loads((root / "i18n/pl.json").read_text())
errors = []
if set(en) != set(pl):
    errors.append(f"key mismatch: en-only={sorted(set(en)-set(pl))} pl-only={sorted(set(pl)-set(en))}")
if en.get("_lang") != "en" or pl.get("_lang") != "pl":
    errors.append("_lang marker wrong")
for k, v in en.items():
    if k != "_lang" and (not isinstance(v, str) or not v.strip()):
        errors.append(f"empty EN value for {k}")
for k, v in pl.items():
    if k != "_lang" and (not isinstance(v, str) or not v.strip()):
        errors.append(f"empty PL value for {k}")

# The applet limit-name map must stay generated from i18n (single source of truth).
try:
    import subprocess
    script = root / "scripts/gen_applet_limitnames.py"
    generated = subprocess.run([sys.executable, str(script), str(root)],
                               capture_output=True, text=True, check=True).stdout
    checked_in = (root / "plasma-applet/package/contents/ui/limitnames.js").read_text(encoding="utf-8")
    if generated != checked_in:
        errors.append("plasma-applet limitnames.js is out of date; run scripts/gen_applet_limitnames.py --write")
except (OSError, subprocess.CalledProcessError) as exc:
    errors.append(f"failed to verify generated applet limit names: {exc}")

# Application limit names must be resolved through i18n keys, not hardcoded maps.
helpers = (root / "src/app/qml/helpers.js").read_text(encoding="utf-8")
if "limitNameKeys" not in helpers or "strings[key]" not in helpers:
    errors.append("helpers.js limitName must translate through i18n keys")
for k, v in en.items():
    if k.startswith("limit") and k in pl and en[k] == pl[k] and k != "limitName":
        errors.append(f"Polish limit translation for {k} equals English")

if errors:
    print("i18n checks failed:")
    for e in errors:
        print(" -", e)
    sys.exit(1)
print(f"i18n checks passed ({len(en)-1} keys)")
