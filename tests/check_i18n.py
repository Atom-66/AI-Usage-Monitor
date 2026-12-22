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
if errors:
    print("i18n checks failed:")
    for e in errors:
        print(" -", e)
    sys.exit(1)
print(f"i18n checks passed ({len(en)-1} keys)")
