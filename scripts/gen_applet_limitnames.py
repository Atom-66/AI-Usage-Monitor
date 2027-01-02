#!/usr/bin/env python3
"""Generate the shared limit-name maps from i18n/{en,pl}.json.

Usage:
    python3 scripts/gen_applet_limitnames.py [repo-root] [--write]

Generates two modules from the single i18n source of truth:
  - plasma-applet/package/contents/ui/limitnames.js (applet, Polish map)
  - src/app/qml/limitnames.js (Qt app helpers, key map resolved through strings)

Without --write both generated modules are printed so tests can verify that
the checked-in files are in sync with the application translations.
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
    ("Hourly limit", "limitHourlyLimit"),
    ("Session limit", "limitSessionLimit"),
    ("Additional limit", "limitAdditionalLimit"),
    ("API key spending limit", "limitApiKeySpendingLimit"),
    ("Monthly budget", "limitMonthlyBudget"),
    ("AI credits this month", "limitAiCreditsThisMonth"),
    ("Premium requests this month", "limitPremiumRequestsThisMonth"),
    ("Opus weekly limit", "limitOpusWeeklyLimit"),
    ("Sonnet weekly limit", "limitSonnetWeeklyLimit"),
    ("Extra usage this month", "limitExtraUsageThisMonth"),
    ("Gemini Models", "limitGroupGeminiModels"),
    ("Claude and GPT models", "limitGroupClaudeGpt"),
    ("Gemini Models — Weekly limit", "limitGeminiModelsWeekly"),
    ("Gemini Models — 5-hour limit", "limitGeminiModels5Hour"),
    ("Claude and GPT models — Weekly limit", "limitClaudeGptWeekly"),
    ("Claude and GPT models — 5-hour limit", "limitClaudeGpt5Hour"),
]

APPLET_OUTPUT = Path("plasma-applet/package/contents/ui/limitnames.js")
APP_OUTPUT = Path("src/app/qml/limitnames.js")
SEPARATOR = " — "


def render_applet(en, pl):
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
        "    if (String(lang || \"\").toLowerCase() !== \"pl\")",
        "        return name;",
        "    var text = String(name || \"\");",
        "    if (Object.prototype.hasOwnProperty.call(POLISH, text))",
        "        return POLISH[text];",
        f"    var idx = text.indexOf({json.dumps(SEPARATOR, ensure_ascii=False)});",
        "    if (idx > 0) {",
        f"        var sep = {json.dumps(SEPARATOR, ensure_ascii=False)};",
        "        var left = text.substring(0, idx);",
        "        var right = text.substring(idx + sep.length);",
        "        var translatedLeft = translate(left, lang);",
        "        var translatedRight = translate(right, lang);",
        "        if (translatedRight !== right && translatedRight.length > 0)",
        "            translatedRight = translatedRight.charAt(0).toLowerCase() + translatedRight.slice(1);",
        "        if (translatedLeft !== left || translatedRight !== right)",
        "            return translatedLeft + sep + translatedRight;",
        "    }",
        "    return text;",
        "}",
        "",
    ])
    return "\n".join(lines)


def render_app(en, pl):
    del pl  # the app resolves keys through the strings JSON for the active language
    lines = [
        ".pragma library",
        "",
        "// Generated from i18n/{en,pl}.json by scripts/gen_applet_limitnames.py.",
        "// Do not edit by hand; run the generator after changing limit translations.",
        "var KEYS = {",
    ]
    for index, (name, key) in enumerate(LIMIT_KEYS):
        if en.get(key) != name:
            raise SystemExit(f"i18n/en.json key {key} must equal limit name {name!r}")
        comma = "," if index + 1 < len(LIMIT_KEYS) else ""
        lines.append(f"    {json.dumps(name, ensure_ascii=False)}: {json.dumps(key)}{comma}")
    lines.extend([
        "};",
        "",
        "function translate(name, strings) {",
        "    if (!strings)",
        "        return name;",
        "    var text = String(name || \"\");",
        "    if (Object.prototype.hasOwnProperty.call(KEYS, text)) {",
        "        var value = strings[KEYS[text]];",
        "        if (typeof value === \"string\" && value.length > 0)",
        "            return value;",
        "        return text;",
        "    }",
        f"    var sep = {json.dumps(SEPARATOR, ensure_ascii=False)};",
        "    var idx = text.indexOf(sep);",
        "    if (idx > 0) {",
        "        var left = text.substring(0, idx);",
        "        var right = text.substring(idx + sep.length);",
        "        var translatedLeft = translate(left, strings);",
        "        var translatedRight = translate(right, strings);",
        "        if (translatedRight !== right && translatedRight.length > 0)",
        "            translatedRight = translatedRight.charAt(0).toLowerCase() + translatedRight.slice(1);",
        "        if (translatedLeft !== left || translatedRight !== right)",
        "            return translatedLeft + sep + translatedRight;",
        "    }",
        "    return text;",
        "}",
        "",
    ])
    return "\n".join(lines)


def main(argv):
    root = Path(argv[1]) if len(argv) > 1 and not argv[1].startswith("--") else Path(".")
    write = "--write" in argv
    print_only = "--stdout" in argv
    en = json.loads((root / "i18n/en.json").read_text(encoding="utf-8"))
    pl = json.loads((root / "i18n/pl.json").read_text(encoding="utf-8"))
    applet = render_applet(en, pl)
    app = render_app(en, pl)
    if write:
        (root / APPLET_OUTPUT).write_text(applet, encoding="utf-8")
        (root / APP_OUTPUT).write_text(app, encoding="utf-8")
    elif print_only:
        sys.stdout.write(applet)
    else:
        sys.stdout.write("--- " + str(APPLET_OUTPUT) + "\n" + applet + "--- " + str(APP_OUTPUT) + "\n" + app)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
