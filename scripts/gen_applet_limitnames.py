#!/usr/bin/env python3
"""Generate the Plasma applet limit-name map from i18n/{en,pl}.json.

Usage:
    python3 scripts/gen_applet_limitnames.py [repo-root] [--write]

Without --write the generated module is printed to stdout so tests can verify
that the checked-in applet file is in sync with the application translations.
"""
import json
import sys
from pathlib import Path

LIMIT_KEYS = [
    ("5-hour limit", "limit5HourLimit"),
    ("Weekly limit", "limitWeeklyLimit"),
    ("Monthly allowance", "limitMonthlyAllowance"),
    ("Daily limit", "limitDailyLimit"),
    ("Monthly limit", "limitMonthlyLimit"),
    ("API key spending limit", "limitApiKeySpendingLimit"),
    ("Monthly budget", "limitMonthlyBudget"),
    ("AI credits this month", "limitAiCreditsThisMonth"),
    ("Premium requests this month", "limitPremiumRequestsThisMonth"),
    ("Opus weekly limit", "limitOpusWeeklyLimit"),
    ("Sonnet weekly limit", "limitSonnetWeeklyLimit"),
    ("Extra usage this month", "limitExtraUsageThisMonth"),
    ("Gemini Models — Weekly limit", "limitGeminiModelsWeekly"),
    ("Gemini Models — 5-hour limit", "limitGeminiModels5Hour"),
    ("Claude and GPT models — Weekly limit", "limitClaudeGptWeekly"),
    ("Claude and GPT models — 5-hour limit", "limitClaudeGpt5Hour"),
]

OUTPUT = Path("plasma-applet/package/contents/ui/limitnames.js")


def render(en, pl):
    lines = [
        ".pragma library",
        "",
        "// Generated from i18n/{en,pl}.json by scripts/gen_applet_limitnames.py.",
        "// Do not edit by hand; run the generator after changing limit translations.",
        "var POLISH = {",
    ]
    for index, (name, key) in enumerate(LIMIT_KEYS):
        if en.get(key) != name:
            raise SystemExit(f"i18n/en.json key {key} must equal limit name {name!r}")
        value = pl.get(key)
        if not isinstance(value, str) or not value.strip():
            raise SystemExit(f"i18n/pl.json key {key} must be a non-empty string")
        comma = "," if index + 1 < len(LIMIT_KEYS) else ""
        lines.append(f"    {json.dumps(name, ensure_ascii=False)}: {json.dumps(value, ensure_ascii=False)}{comma}")
    lines.extend([
        "};",
        "",
        "function translate(name, lang) {",
        "    if (String(lang || \"\").toLowerCase() === \"pl\" && Object.prototype.hasOwnProperty.call(POLISH, name))",
        "        return POLISH[name];",
        "    return name;",
        "}",
        "",
    ])
    return "\n".join(lines)


def main(argv):
    root = Path(argv[1]) if len(argv) > 1 and not argv[1].startswith("--") else Path(".")
    en = json.loads((root / "i18n/en.json").read_text(encoding="utf-8"))
    pl = json.loads((root / "i18n/pl.json").read_text(encoding="utf-8"))
    content = render(en, pl)
    if "--write" in argv:
        target = root / OUTPUT
        target.write_text(content, encoding="utf-8")
    else:
        sys.stdout.write(content)


if __name__ == "__main__":
    main(sys.argv)
