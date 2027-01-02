#!/usr/bin/env python3
"""Verify the Plasma applet CLI fast path never triggers a direct refresh.

The applet polls `aium-ctl applet-json` (or `snapshot --no-direct`) and must
resolve via the daemon or the cache file quickly, even when no daemon is
running. Without this guard the old fallback ran a full direct provider fetch
with network requests and CLI subprocesses inside the Plasma shell's polling
cycle.
"""
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

binary = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path("aium-ctl")
if not binary.is_file():
    print(f"aium-ctl binary not found: {binary}", file=sys.stderr)
    sys.exit(1)

errors = []


def run(args, env, timeout=8):
    started = time.monotonic()
    proc = subprocess.run(
        [str(binary), *args],
        env=env,
        capture_output=True,
        text=True,
        timeout=timeout,
    )
    return proc, time.monotonic() - started


with tempfile.TemporaryDirectory(prefix="aium-ctl-test-") as tmp:
    root = Path(tmp)
    cache_dir = root / "cache"
    cache_dir.mkdir()
    cache_file = cache_dir / "snapshot.json"
    env = os.environ.copy()
    env.update(
        {
            "AIUM_CONFIG": str(root / "config.json"),
            "AIUM_DATA_DIR": str(root / "data"),
            "AIUM_CACHE_DIR": str(cache_dir),
            "DBUS_SESSION_BUS_ADDRESS": f"unix:path={root}/no-session-bus",
            "AIUM_FORCE_LOCAL": "1",
        }
    )

    sample = {
        "providers": [
            {
                "id": "opencode-go",
                "type": "opencode-go",
                "name": "OpenCode Go",
                "configured": True,
                "limits": [],
            }
        ],
        "settings": {
            "showRemaining": False,
            "warnThreshold": 60,
            "highThreshold": 80,
            "criticalThreshold": 95,
        },
        "lastSync": "2026-12-26T12:00:00Z",
    }

    # 1. No daemon, no cache: applet-json must fail fast without direct fetching.
    proc, elapsed = run(["applet-json"], env)
    if proc.returncode == 0 or "no snapshot available" not in proc.stdout:
        errors.append(f"applet-json without cache: rc={proc.returncode} stdout={proc.stdout!r}")
    if elapsed > 2.0:
        errors.append(f"applet-json without cache took {elapsed:.2f}s (expected < 2s, no direct fetch)")

    # 2. No daemon, cache present: applet-json returns the cached snapshot fast.
    cache_file.write_text(json.dumps(sample))
    proc, elapsed = run(["applet-json"], env)
    if proc.returncode != 0:
        errors.append(f"applet-json with cache failed: rc={proc.returncode} stderr={proc.stderr!r}")
    else:
        try:
            parsed = json.loads(proc.stdout)
            if parsed.get("providers") != sample["providers"]:
                errors.append("applet-json did not return cached providers")
        except json.JSONDecodeError as exc:
            errors.append(f"applet-json output is not JSON: {exc}")
    if elapsed > 2.0:
        errors.append(f"applet-json with cache took {elapsed:.2f}s (expected < 2s)")

    # 3. snapshot --json --no-direct must also stay cache-only and fast.
    proc, elapsed = run(["snapshot", "--json", "--no-direct"], env)
    if proc.returncode != 0:
        errors.append(f"snapshot --no-direct with cache failed: rc={proc.returncode}")
    if elapsed > 2.0:
        errors.append(f"snapshot --no-direct took {elapsed:.2f}s (expected < 2s)")
    cache_file.unlink()
    proc, elapsed = run(["snapshot", "--json", "--no-direct"], env)
    if proc.returncode == 0 or "no snapshot available" not in proc.stdout:
        errors.append(f"snapshot --no-direct without cache must fail cleanly: rc={proc.returncode}")
    if elapsed > 2.0:
        errors.append(f"snapshot --no-direct without cache took {elapsed:.2f}s (expected < 2s)")

    # 4. refresh --no-direct must not launch a direct refresh when the daemon is absent.
    proc, elapsed = run(["refresh", "--no-direct"], env)
    if proc.returncode == 0 or "daemon unavailable" not in proc.stdout:
        errors.append(f"refresh --no-direct without daemon must fail cleanly: rc={proc.returncode} stdout={proc.stdout!r}")
    if elapsed > 2.0:
        errors.append(f"refresh --no-direct without daemon took {elapsed:.2f}s (expected < 2s)")

# --- Regression checks: read-only direct snapshot, per-provider refresh, flags/exit codes ---


def write_script(path, log, json_body=None, sleep_s=0):
    path.parent.mkdir(parents=True, exist_ok=True)
    lines = ["#!/bin/sh"]
    if log is not None:
        lines.append(f"echo run >> '{log}'")
    if sleep_s:
        lines.append(f"sleep {sleep_s}")
    if json_body is not None:
        lines.append("cat <<'AIUM_JSON'")
        lines.append(json_body)
        lines.append("AIUM_JSON")
    path.write_text("\n".join(lines) + "\n")
    path.chmod(0o755)


def iso_env(root, config, data_dir=None, cache_dir=None, extra=None):
    home = root / "home"
    home.mkdir(exist_ok=True)
    env = {
        "HOME": str(home),
        "PATH": "/usr/bin:/bin",
        "LANG": "C.UTF-8",
        "AIUM_CONFIG": str(config),
        "AIUM_DATA_DIR": str(data_dir or (root / "data")),
        "AIUM_CACHE_DIR": str(cache_dir or (root / "cache")),
        "DBUS_SESSION_BUS_ADDRESS": f"unix:path={root}/no-session-bus",
        "AIUM_FORCE_LOCAL": "1",
        "AIUM_ALLOW_MEMORY_SECRETS": "1",
    }
    if extra:
        env.update(extra)
    return env


def usage_json(fraction):
    return json.dumps(
        {
            "status": "SUCCESS",
            "command": {
                "name": "usage",
                "data": {
                    "groups": [
                        {
                            "name": "Gemini Models",
                            "buckets": [
                                {
                                    "id": "gemini-weekly",
                                    "name": "Weekly Limit Remaining",
                                    "window": "weekly",
                                    "remaining_fraction": fraction,
                                    "reset_time": "2026-12-29T03:57:45Z",
                                }
                            ],
                        }
                    ]
                },
            },
        }
    )


def provider_by_id(payload, pid):
    for item in payload.get("providers", []):
        if item.get("id") == pid:
            return item
    return None


# 5. snapshot --direct is read-only: no config/history/cache writes, no notifications.
with tempfile.TemporaryDirectory(prefix="aium-ctl-ro-") as tmp:
    root = Path(tmp)
    config = root / "config.json"
    agy_json = usage_json(0.10)  # 90% used -> would cross the critical threshold
    script = root / "bin" / "agy-critical"
    write_script(script, root / "agy.log", agy_json)
    config.write_text(
        json.dumps(
            {
                "providers": [
                    {
                        "id": "ag-one",
                        "type": "antigravity",
                        "name": "AG One",
                        "enabled": True,
                        "options": {"cliPath": str(script)},
                    }
                ]
            }
        )
    )
    config_bytes = config.read_bytes()
    env = iso_env(root, config)
    proc, elapsed = run(["snapshot", "--direct"], env, timeout=20)
    if proc.returncode != 0:
        errors.append(f"snapshot --direct failed: rc={proc.returncode} stdout={proc.stdout!r} stderr={proc.stderr!r}")
    else:
        try:
            payload = json.loads(proc.stdout)
        except json.JSONDecodeError as exc:
            errors.append(f"snapshot --direct output is not JSON: {exc}")
        else:
            p = provider_by_id(payload, "ag-one")
            if not p:
                errors.append("snapshot --direct payload missing ag-one")
            else:
                percents = [l.get("percent") for l in p.get("limits", [])]
                if not any(isinstance(v, (int, float)) and v >= 89 for v in percents):
                    errors.append(f"snapshot --direct payload limits unexpected: {percents!r}")
    if config.read_bytes() != config_bytes:
        errors.append("snapshot --direct modified config.json")
    data_dir = root / "data"
    left_db = list(data_dir.glob("*.db")) + list(data_dir.glob("*.db-wal")) if data_dir.exists() else []
    if left_db:
        errors.append(f"snapshot --direct created history files: {left_db}")
    cache_dir = root / "cache"
    if (cache_dir / "snapshot.json").exists():
        errors.append("snapshot --direct wrote cache/snapshot.json")
    if "notification not delivered" in proc.stderr:
        errors.append("snapshot --direct attempted to send a notification")
    if not (root / "agy.log").exists():
        errors.append("snapshot --direct did not fetch the configured provider")

# 6. snapshot --direct timeout must fail with a clear error instead of returning an
# incomplete snapshot with exit code 0, and must stay read-only.
with tempfile.TemporaryDirectory(prefix="aium-ctl-timeout-") as tmp:
    root = Path(tmp)
    config = root / "config.json"
    script = root / "bin" / "agy-slow"
    write_script(script, None, usage_json(0.5), sleep_s=5)
    config.write_text(
        json.dumps(
            {
                "providers": [
                    {
                        "id": "ag-slow",
                        "type": "antigravity",
                        "name": "AG Slow",
                        "enabled": True,
                        "options": {"cliPath": str(script)},
                    }
                ]
            }
        )
    )
    env = iso_env(root, config, extra={"AIUM_DIRECT_TIMEOUT_MS": "400"})
    proc, elapsed = run(["snapshot", "--direct"], env, timeout=10)
    if proc.returncode == 0:
        errors.append(f"snapshot --direct timeout must not exit 0: stdout={proc.stdout!r}")
    if "timed out" not in (proc.stdout + proc.stderr):
        errors.append(f"snapshot --direct timeout missing message: stdout={proc.stdout!r} stderr={proc.stderr!r}")
    if proc.stdout.strip().startswith("{"):
        errors.append("snapshot --direct timeout printed a partial snapshot")
    if elapsed > 4.5:
        errors.append(f"snapshot --direct timeout took {elapsed:.2f}s (expected < 4.5s)")
    cache_dir = root / "cache"
    if (cache_dir / "snapshot.json").exists():
        errors.append("snapshot --direct timeout wrote cache/snapshot.json")
    data_dir = root / "data"
    if data_dir.exists() and (list(data_dir.glob("*.db")) or list(data_dir.glob("*.db-wal"))):
        errors.append("snapshot --direct timeout created history files")

# 7. refresh --direct <providerId> refreshes only the selected provider; no id = all;
# unknown provider fails without invoking any provider CLI.
with tempfile.TemporaryDirectory(prefix="aium-ctl-refresh-") as tmp:
    root = Path(tmp)
    config = root / "config.json"
    log_one = root / "ag-one.log"
    log_two = root / "ag-two.log"
    script_one = root / "bin" / "agy-one"
    script_two = root / "bin" / "agy-two"
    write_script(script_one, log_one, usage_json(0.40))
    write_script(script_two, log_two, usage_json(0.70))
    config.write_text(
        json.dumps(
            {
                "providers": [
                    {
                        "id": "ag-one",
                        "type": "antigravity",
                        "name": "AG One",
                        "enabled": True,
                        "order": 0,
                        "options": {"cliPath": str(script_one)},
                    },
                    {
                        "id": "ag-two",
                        "type": "antigravity",
                        "name": "AG Two",
                        "enabled": True,
                        "order": 1,
                        "options": {"cliPath": str(script_two)},
                    },
                ]
            }
        )
    )

    def log_lines(path):
        return len(path.read_text().splitlines()) if path.exists() else 0

    env = iso_env(root, config)
    proc, _ = run(["refresh", "--direct", "ag-one"], env, timeout=20)
    if proc.returncode != 0:
        errors.append(f"refresh --direct ag-one failed: rc={proc.returncode} stdout={proc.stdout!r} stderr={proc.stderr!r}")
    else:
        try:
            payload = json.loads(proc.stdout)
        except json.JSONDecodeError as exc:
            errors.append(f"refresh --direct ag-one output is not JSON: {exc}")
        else:
            if not provider_by_id(payload, "ag-one"):
                errors.append("refresh --direct ag-one payload missing ag-one")
    if log_lines(log_one) != 1:
        errors.append(f"refresh --direct ag-one expected 1 call to ag-one, got {log_lines(log_one)}")
    if log_lines(log_two) != 0:
        errors.append(f"refresh --direct ag-one must not refresh ag-two, got {log_lines(log_two)} calls")

    proc, _ = run(["refresh", "--direct", "ag-two"], env, timeout=20)
    if proc.returncode != 0:
        errors.append(f"refresh --direct ag-two failed: rc={proc.returncode} stdout={proc.stdout!r}")
    if log_lines(log_two) != 1 or log_lines(log_one) != 1:
        errors.append(
            f"refresh --direct ag-two calls unexpected: ag-one={log_lines(log_one)} ag-two={log_lines(log_two)}"
        )

    proc, _ = run(["refresh", "--direct"], env, timeout=20)
    if proc.returncode != 0:
        errors.append(f"refresh --direct (all) failed: rc={proc.returncode} stdout={proc.stdout!r}")
    if log_lines(log_one) != 2 or log_lines(log_two) != 2:
        errors.append(
            f"refresh --direct (all) must refresh both providers: ag-one={log_lines(log_one)} ag-two={log_lines(log_two)}"
        )

    proc, _ = run(["refresh", "--direct", "missing-provider"], env, timeout=20)
    if proc.returncode == 0:
        errors.append(f"refresh --direct unknown provider must fail: rc={proc.returncode} stdout={proc.stdout!r}")
    if "provider" not in (proc.stdout + proc.stderr).lower():
        errors.append(f"refresh --direct unknown provider missing message: {proc.stdout!r}")
    if log_lines(log_one) != 2 or log_lines(log_two) != 2:
        errors.append("refresh --direct unknown provider must not invoke any provider")

# 8. --json format is uniform: compact with --json, indented without, regardless of source.
with tempfile.TemporaryDirectory(prefix="aium-ctl-json-") as tmp:
    root = Path(tmp)
    cache_dir = root / "cache"
    cache_dir.mkdir()
    (cache_dir / "snapshot.json").write_text(json.dumps({"providers": [], "lastSync": "2026-12-26T12:00:00Z"}))
    env = iso_env(root, root / "config.json", cache_dir=cache_dir)
    compact_proc, _ = run(["snapshot", "--json", "--no-direct"], env)
    pretty_proc, _ = run(["snapshot", "--no-direct"], env)
    if compact_proc.returncode != 0 or pretty_proc.returncode != 0:
        errors.append(
            f"snapshot format test failed: compact rc={compact_proc.returncode} pretty rc={pretty_proc.returncode}"
        )
    else:
        compact_text = compact_proc.stdout.strip()
        pretty_text = pretty_proc.stdout.strip()
        try:
            compact_obj = json.loads(compact_text)
            pretty_obj = json.loads(pretty_text)
        except json.JSONDecodeError as exc:
            errors.append(f"snapshot format outputs are not JSON: {exc}")
        else:
            if compact_obj != pretty_obj:
                errors.append("snapshot --json and default output differ in content")
            if "\n" in compact_text:
                errors.append("snapshot --json must be compact single-line JSON")
            if "\n" not in pretty_text:
                errors.append("snapshot default output must be indented JSON")

    # settings get uses the same format rule in direct read-only mode.
    config = root / "config.json"
    config.write_text(
        json.dumps(
            {
                "providers": [
                    {
                        "id": "ag-one",
                        "type": "antigravity",
                        "name": "AG One",
                        "enabled": True,
                        "options": {"cliPath": "/nonexistent/agy"},
                    }
                ]
            }
        )
    )
    settings_env = iso_env(root, config, data_dir=root / "sdata", cache_dir=root / "scache")
    compact_proc, _ = run(["settings", "get", "--direct", "--json"], settings_env)
    pretty_proc, _ = run(["settings", "get", "--direct"], settings_env)
    if compact_proc.returncode != 0 or pretty_proc.returncode != 0:
        errors.append(
            f"settings get format failed: compact rc={compact_proc.returncode} pretty rc={pretty_proc.returncode}"
        )
    else:
        if "\n" in compact_proc.stdout.strip():
            errors.append("settings get --json must be compact single-line JSON")
        if "\n" not in pretty_proc.stdout.strip():
            errors.append("settings get default output must be indented JSON")
        try:
            c = json.loads(compact_proc.stdout)
            p = json.loads(pretty_proc.stdout)
            if c != p:
                errors.append("settings get --json and default output differ in content")
        except json.JSONDecodeError as exc:
            errors.append(f"settings get output is not JSON: {exc}")

# 9. Invalid arguments and unknown options/subcommands return usage errors (exit 2).
with tempfile.TemporaryDirectory(prefix="aium-ctl-usage-") as tmp:
    root = Path(tmp)
    env = iso_env(root, root / "config.json")
    usage_cases = [
        (["snapshot", "--bogus"], "unknown option"),
        (["snapshot", "--direct", "extra"], "unexpected argument"),
        (["refresh", "--direct", "--no-direct"], "mutually exclusive"),
        (["refresh", "bad/id"], "invalid provider id"),
        (["refresh", "a", "b"], "unexpected argument"),
        (["providers", "--direct"], "not valid for providers"),
        (["version", "--json"], "not valid for version"),
        (["settings", "bogus"], "unknown settings subcommand"),
        (["settings", "get", "extra"], "unexpected argument"),
        (["history", "nope"], "invalid days"),
        (["history", "0"], "invalid days"),
        (["history", "3651"], "invalid days"),
        (["history", "30", "extra"], "unexpected argument"),
        (["export", "nope"], "invalid days"),
        (["export", "30", "a", "b"], "unexpected argument"),
        (["history", "--bogus"], "unknown option"),
        (["unknown-command"], "Unknown command"),
    ]
    for args, expected in usage_cases:
        proc, elapsed = run(args, env, timeout=8)
        if proc.returncode != 2:
            errors.append(f"{' '.join(args)}: expected rc=2, got rc={proc.returncode} stdout={proc.stdout!r}")
        if expected not in proc.stdout:
            errors.append(f"{' '.join(args)}: missing {expected!r} in stdout={proc.stdout!r}")
        if elapsed > 2.0:
            errors.append(f"{' '.join(args)}: took {elapsed:.2f}s (expected fast usage error)")

# 10. Read-only direct commands (diagnose/history/settings/setup-info/providers) never
# create config/history/cache files; export --direct writes only the requested target.
with tempfile.TemporaryDirectory(prefix="aium-ctl-readonly-") as tmp:
    root = Path(tmp)
    env = iso_env(root, root / "config.json")
    direct_cases = [
        (["diagnose", "--direct"], "json"),
        (["history", "--direct", "7"], "json"),
        (["settings", "get", "--direct"], "json"),
        (["setup-info", "--direct"], "json"),
        (["providers", "--json"], "json"),
        (["version"], "text"),
    ]
    for args, kind in direct_cases:
        proc, elapsed = run(args, env, timeout=12)
        if proc.returncode != 0:
            errors.append(
                f"{' '.join(args)} failed: rc={proc.returncode} stdout={proc.stdout!r} stderr={proc.stderr!r}"
            )
        elif kind == "json":
            try:
                json.loads(proc.stdout)
            except json.JSONDecodeError as exc:
                errors.append(f"{' '.join(args)} output is not JSON: {exc}")
        if elapsed > 8.0:
            errors.append(f"{' '.join(args)} took {elapsed:.2f}s (expected fast local read-only path)")

    if (root / "config.json").exists():
        errors.append("read-only direct commands created config.json")
    data_dir = root / "data"
    if data_dir.exists() and any(data_dir.iterdir()):
        errors.append(f"read-only direct commands created data files: {[p.name for p in data_dir.iterdir()]}")
    cache_dir = root / "cache"
    if (cache_dir / "snapshot.json").exists():
        errors.append("read-only direct commands wrote cache/snapshot.json")

    # history --direct output has the currency-aware history sections and a compact form.
    hist_proc, _ = run(["history", "--direct", "7", "--json"], env, timeout=12)
    if hist_proc.returncode != 0:
        errors.append(f"history --direct --json failed: rc={hist_proc.returncode} stdout={hist_proc.stdout!r}")
    else:
        if "\n" in hist_proc.stdout.strip():
            errors.append("history --direct --json must be compact single-line JSON")
        try:
            hist_payload = json.loads(hist_proc.stdout)
        except json.JSONDecodeError as exc:
            errors.append(f"history --direct --json output is not JSON: {exc}")
        else:
            for key in ("daily", "providers", "models", "limits", "forecast"):
                if key not in hist_payload:
                    errors.append(f"history payload missing {key!r}")

    # export --direct writes only the explicit target file and nothing else.
    export_file = root / "custom-export.json"
    exp_proc, _ = run(["export", "--direct", "7", str(export_file)], env, timeout=12)
    if exp_proc.returncode != 0:
        errors.append(f"export --direct failed: rc={exp_proc.returncode} stdout={exp_proc.stdout!r} stderr={exp_proc.stderr!r}")
    if not export_file.exists():
        errors.append("export --direct did not create the requested file")
    else:
        try:
            exported = json.loads(export_file.read_text())
        except json.JSONDecodeError as exc:
            errors.append(f"export --direct wrote invalid JSON: {exc}")
        else:
            for key in ("daily", "limits", "forecast"):
                if key not in exported:
                    errors.append(f"export file missing {key!r}")
    if not exp_proc.stdout.startswith("OK:"):
        errors.append(f"export --direct stdout must start with OK: {exp_proc.stdout!r}")
    if (root / "config.json").exists():
        errors.append("export --direct created config.json")
    if data_dir.exists() and any(data_dir.iterdir()):
        errors.append(f"export --direct created unexpected data files: {[p.name for p in data_dir.iterdir()]}")

    # An unwritable export target is a clear exit-1 error, not a silent success.
    bad_file = root / "missing-dir" / "export.json"
    bad_proc, _ = run(["export", "--direct", "7", str(bad_file)], env, timeout=12)
    if bad_proc.returncode != 1:
        errors.append(f"export --direct to missing dir must exit 1: rc={bad_proc.returncode} stdout={bad_proc.stdout!r}")
    if "ERROR:" not in bad_proc.stdout:
        errors.append(f"export --direct failure must print ERROR:: stdout={bad_proc.stdout!r}")

if errors:
    print("aium-ctl applet fast-path checks failed:")
    for err in errors:
        print(" -", err)
    sys.exit(1)
print("aium-ctl applet fast-path checks passed")
