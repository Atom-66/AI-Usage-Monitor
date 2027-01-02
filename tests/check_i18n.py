#!/usr/bin/env python3
"""i18n regression checks for AI Usage Monitor.

Verifies:
  * EN/PL key parity, non-empty values, _lang markers
  * limit-name maps generated from i18n stay in sync (app + Plasma applet)
  * translation call sites reference existing keys (missing keys fail)
  * every i18n key is used (unused keys fail, with documented dynamic families)
  * backend msg* catalog templates are valid and complete in EN/PL
  * QML contains no new hardcoded user-visible strings
  * built-in self-test proves a deliberately missing key, unused key,
    broken template and hardcoded QML string all make the check fail
"""
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

# Keys selected dynamically rather than by a literal reference:
#   msg*   backend message catalog matched by text in core/i18n.cpp
#   limit* limit names resolved through generated maps and localizeLimitName()
#   src_*  subscription source labels built as "src_" + source
DYNAMIC_KEY_PREFIXES = ("msg", "limit", "src_")

# Message-provider keys resolved via generated maps (never referenced literally).
GENERATED_PREFIXES = ("limit",)

# Technical/identifier literals allowed in QML text/placeholder properties.
ALLOWED_QML_LITERALS = {
    "https://hermes.example.com",
    "OPENCODE_GO_API_KEY",
    "USD",
    "YYYY-MM-DD",
    "active",
    "OpenCode Go",
    "EUR=1.08, GBP=1.27",
    "AI Usage Monitor",
    "aiusage.atomicmc.pl",
    "github.com/Atom-66/AI-Usage-Monitor",
}

TEXT_PROPERTY_RE = re.compile(
    r'\b(?:text|toolTipMainText|toolTipSubText|placeholderText|label|title)\s*:\s*"([^"]*)"'
)

TRANSLATION_CALL_PATTERNS = [
    ("H.t", re.compile(r'H\.t\(\s*[^,()]+,\s*["\']([A-Za-z0-9_]+)["\']')),
    ("t(strings)", re.compile(r'(?<![\w.])t\(\s*strings\s*,\s*["\']([A-Za-z0-9_]+)["\']')),
    ("translationText", re.compile(r'translationText\(\s*[^,()]+,\s*["\']([A-Za-z0-9_]+)["\']')),
    ("notificationText", re.compile(r'notificationText\(\s*[^,()]+,\s*["\']([A-Za-z0-9_]+)["\']')),
    ("i18nText", re.compile(r'i18nText\(\s*[^,()]+,\s*["\']([A-Za-z0-9_]+)["\']')),
]
APP_ROOT_T_CALL = re.compile(r'\broot\.t\(\s*["\']([A-Za-z0-9_]+)["\']')

QUOTED_TOKEN_RE = re.compile(r'["\']([A-Za-z0-9_]+)["\']')
PLACEHOLDER_RE = re.compile(r'%([1-9])')


def compile_msg_template(text):
    """Returns (ok, placeholder_numbers). Placeholders must be %1..%N in order."""
    numbers = [int(m.group(1)) for m in PLACEHOLDER_RE.finditer(text)]
    expected = list(range(1, len(numbers) + 1))
    return numbers == expected, numbers


def load_catalog(root, lang):
    path = root / "i18n" / f"{lang}.json"
    return json.loads(path.read_text(encoding="utf-8"))


def check_catalogs(root, errors):
    en = load_catalog(root, "en")
    pl = load_catalog(root, "pl")
    if set(en) != set(pl):
        errors.append(f"key mismatch: en-only={sorted(set(en) - set(pl))} pl-only={sorted(set(pl) - set(en))}")
    if en.get("_lang") != "en" or pl.get("_lang") != "pl":
        errors.append("_lang marker wrong")
    for k, v in en.items():
        if k != "_lang" and (not isinstance(v, str) or not v.strip()):
            errors.append(f"empty EN value for {k}")
    for k, v in pl.items():
        if k != "_lang" and (not isinstance(v, str) or not v.strip()):
            errors.append(f"empty PL value for {k}")
    for k in en:
        if k.startswith("msg") and k in pl and en[k] == pl[k]:
            errors.append(f"Polish backend message translation for {k} equals English")
    for k, v in en.items():
        if not k.startswith("msg") or not isinstance(v, str):
            continue
        ok, numbers = compile_msg_template(v)
        if not ok:
            errors.append(f"EN backend template {k} must use %1..%N placeholders in order")
        pv = pl.get(k, "")
        if isinstance(pv, str):
            ok_pl, pl_numbers = compile_msg_template(pv)
            if not ok_pl:
                errors.append(f"PL backend template {k} must use %1..%N placeholders in order")
            if sorted(pl_numbers) != sorted(numbers):
                errors.append(f"PL backend template {k} placeholder set {pl_numbers} differs from EN {numbers}")
    for k, v in en.items():
        if k.startswith("limit") and k in pl and en[k] == pl[k] and k != "limitName":
            errors.append(f"Polish limit translation for {k} equals English")
    return en, pl


def check_generated_limit_maps(root, errors):
    script = root / "scripts" / "gen_applet_limitnames.py"
    try:
        result = subprocess.run([sys.executable, str(script), str(root)],
                                capture_output=True, text=True, check=True)
    except (OSError, subprocess.CalledProcessError) as exc:
        errors.append(f"failed to generate limit-name maps: {exc}")
        return
    sections = re.split(r"^--- (.+)\n", result.stdout, flags=re.M)
    # sections = ["", path1, content1, path2, content2, ...]
    generated = {}
    for index in range(1, len(sections) - 1, 2):
        generated[sections[index].strip()] = sections[index + 1]
    for rel, content in generated.items():
        target = root / rel
        if not target.exists():
            errors.append(f"generated limit map missing: {rel}")
        elif target.read_text(encoding="utf-8") != content:
            errors.append(f"{rel} is out of date; run scripts/gen_applet_limitnames.py --write")
    for required in ("plasma-applet/package/contents/ui/limitnames.js", "src/app/qml/limitnames.js"):
        if required not in generated:
            errors.append(f"generator did not emit {required}")
    helpers = (root / "src/app/qml/helpers.js").read_text(encoding="utf-8")
    if 'LimitNames.translate(' not in helpers or 'limitNameKeys' in helpers:
        errors.append("helpers.js limitName must use generated limitnames.js map")
    applet_main = (root / "plasma-applet/package/contents/ui/main.qml").read_text(encoding="utf-8")
    if "LimitNames.translate(" not in applet_main:
        errors.append("applet must translate limit names through generated limitnames.js")


def source_files(root):
    files = []
    for pattern in ("src/**/*.qml", "src/**/*.js", "src/**/*.cpp", "src/**/*.h",
                    "plasma-applet/**/*.qml", "plasma-applet/**/*.js",
                    "tests/*.cpp", "tests/*.h"):
        files.extend(root.glob(pattern))
    return sorted(set(files))


def check_references(root, en, errors):
    keys = set(en) - {"_lang"}
    files = source_files(root)
    referenced = set()
    dynamic_prefixes = set()
    for path in files:
        text = path.read_text(encoding="utf-8", errors="ignore")
        for m in QUOTED_TOKEN_RE.finditer(text):
            if m.group(1) in keys:
                referenced.add(m.group(1))
        applet_main = path.name == "main.qml" and "plasma-applet" in path.as_posix()
        for name, pattern in TRANSLATION_CALL_PATTERNS:
            for m in pattern.finditer(text):
                token = m.group(1)
                if token in keys:
                    referenced.add(token)
                elif token.endswith("_") and any(k.startswith(token) for k in keys):
                    dynamic_prefixes.add(token)
                elif path.suffix != ".py" and token not in ("src_",):
                    errors.append(f"missing i18n key '{token}' referenced via {name} in {path.relative_to(root)}")
        if not applet_main:
            for m in APP_ROOT_T_CALL.finditer(text):
                token = m.group(1)
                if token not in keys:
                    errors.append(f"missing i18n key '{token}' referenced via root.t in {path.relative_to(root)}")
    dynamic_keys = set()
    for key in keys:
        if key.startswith(DYNAMIC_KEY_PREFIXES):
            dynamic_keys.add(key)
        if any(key.startswith(p) for p in dynamic_prefixes):
            dynamic_keys.add(key)
    unused = sorted(keys - referenced - dynamic_keys)
    for k in unused:
        errors.append(f"unused i18n key: {k}")
    return referenced, dynamic_keys


def allowed_qml_literal(value):
    if value in ALLOWED_QML_LITERALS:
        return True
    if not re.search(r"[A-Za-z]", value):
        return True  # symbols only (arrows, "max " fix is gone, bullets)
    if re.fullmatch(r"[A-Z0-9_]+", value):
        return True  # env var names, currency codes, date format masks
    if re.fullmatch(r"https?://[^\s]+", value):
        return True
    if re.fullmatch(r"[a-z0-9.-]+\.[a-z]{2,}", value):
        return True  # domain names / website labels
    return False


def check_qml_hardcoded(root, errors):
    qml_files = sorted(list((root / "src/app/qml").glob("*.qml"))
                       + [root / "plasma-applet/package/contents/ui/main.qml"])
    for path in qml_files:
        lines = path.read_text(encoding="utf-8").splitlines()
        rel = path.relative_to(root)
        for number, line in enumerate(lines, 1):
            stripped = line.strip()
            if stripped.startswith("//"):
                continue
            for m in TEXT_PROPERTY_RE.finditer(line):
                value = m.group(1)
                if not re.search(r"[A-Za-z]", value):
                    continue
                if any(call in line for call in ("H.t(", "root.t(", "strings", "t(")):
                    continue
                if allowed_qml_literal(value):
                    continue
                errors.append(f"hardcoded QML string in {rel}:{number}: {value!r}")
            # Applet inline t(en, pl): every root.t() call must carry both languages.
            if "root.t(" in line:
                for tm in re.finditer(r"root\.t\(([^)]*)\)", line):
                    args = tm.group(1)
                    if len(re.findall(r'"[^"]*"', args)) < 2 and ")" not in args:
                        errors.append(f"applet t() call without EN/PL pair in {rel}:{number}")
            if path.name == "main.qml" and "plasma-applet" in rel.as_posix():
                for m in re.finditer(r'text:\s*"([^"]*)"', line):
                    value = m.group(1)
                    if re.search(r"[A-Za-z]", value) and "root.t(" not in line and not allowed_qml_literal(value):
                        errors.append(f"hardcoded applet text in {rel}:{number}: {value!r}")


def run_checks(root):
    errors = []
    en, pl = check_catalogs(root, errors)
    check_generated_limit_maps(root, errors)
    check_references(root, en, errors)
    check_qml_hardcoded(root, errors)
    return errors, en


def copy_tree_for_selftest(root, dest):
    for folder in ("i18n", "src", "plasma-applet"):
        shutil.copytree(root / folder, dest / folder)
    scripts = dest / "scripts"
    scripts.mkdir(parents=True, exist_ok=True)
    shutil.copy2(root / "scripts" / "gen_applet_limitnames.py", scripts / "gen_applet_limitnames.py")
    tests = dest / "tests"
    tests.mkdir(parents=True, exist_ok=True)
    for f in (root / "tests").glob("*.cpp"):
        shutil.copy2(f, tests / f.name)


def run_checker(root):
    result = subprocess.run([sys.executable, str(Path(__file__).resolve()), str(root), "--no-self-test"],
                            capture_output=True, text=True)
    return result.returncode, result.stdout + result.stderr


def self_test(root):
    failures = []
    with tempfile.TemporaryDirectory(prefix="aium-i18n-selftest-") as td:
        temp = Path(td)
        copy_tree_for_selftest(root, temp)
        rc, output = run_checker(temp)
        if rc != 0:
            return [f"i18n self-test baseline failed: {output.strip()}"]

        en_path = temp / "i18n/en.json"
        pl_path = temp / "i18n/pl.json"
        original_en = en_path.read_text(encoding="utf-8")
        original_pl = pl_path.read_text(encoding="utf-8")

        # 1. Missing key referenced from QML must fail.
        en = json.loads(original_en)
        en.pop("refresh", None)
        en_path.write_text(json.dumps(en, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        pl = json.loads(original_pl)
        pl.pop("refresh", None)
        pl_path.write_text(json.dumps(pl, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        rc, output = run_checker(temp)
        if rc == 0 or "missing i18n key 'refresh'" not in output:
            failures.append("self-test: missing referenced key did not fail the check")
        en_path.write_text(original_en, encoding="utf-8")
        pl_path.write_text(original_pl, encoding="utf-8")

        # 2. Unused key must fail.
        en = json.loads(original_en)
        en["unusedSelfTestKey"] = "Unused"
        en_path.write_text(json.dumps(en, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        pl = json.loads(original_pl)
        pl["unusedSelfTestKey"] = "Nieused"
        pl_path.write_text(json.dumps(pl, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        rc, output = run_checker(temp)
        if rc == 0 or "unused i18n key: unusedSelfTestKey" not in output:
            failures.append("self-test: unused key did not fail the check")
        en_path.write_text(original_en, encoding="utf-8")
        pl_path.write_text(original_pl, encoding="utf-8")

        # 3. Missing key in PL parity must fail.
        pl = json.loads(original_pl)
        pl.pop("refresh", None)
        pl_path.write_text(json.dumps(pl, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        rc, output = run_checker(temp)
        if rc == 0 or "key mismatch" not in output:
            failures.append("self-test: PL/en parity mismatch did not fail the check")
        pl_path.write_text(original_pl, encoding="utf-8")

        # 4. Broken backend template placeholder must fail.
        pl = json.loads(original_pl)
        pl["msgBudgetUnavailable"] = "budżet: brak %1 i %3"
        pl_path.write_text(json.dumps(pl, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        rc, output = run_checker(temp)
        if rc == 0 or "msgBudgetUnavailable" not in output:
            failures.append("self-test: broken backend template did not fail the check")
        pl_path.write_text(original_pl, encoding="utf-8")

        # 5. Hardcoded QML string must fail.
        usage = temp / "src/app/qml/UsageView.qml"
        original_usage = usage.read_text(encoding="utf-8")
        usage.write_text(original_usage + '\nLabel { text: "Hardcoded self test string" }\n', encoding="utf-8")
        rc, output = run_checker(temp)
        if rc == 0 or "hardcoded QML string" not in output:
            failures.append("self-test: hardcoded QML string did not fail the check")
        usage.write_text(original_usage, encoding="utf-8")

        rc, output = run_checker(temp)
        if rc != 0:
            failures.append(f"i18n self-test restore failed: {output.strip()}")
    return failures


def main(argv):
    root = Path(argv[1]) if len(argv) > 1 and not argv[1].startswith("--") else Path(".")
    errors, en = run_checks(root)
    if "--no-self-test" not in argv and not errors:
        errors.extend(self_test(root))
    if errors:
        print("i18n checks failed:")
        for e in errors:
            print(" -", e)
        return 1
    print(f"i18n checks passed ({len(en) - 1} keys)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
