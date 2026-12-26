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

if errors:
    print("aium-ctl applet fast-path checks failed:")
    for err in errors:
        print(" -", err)
    sys.exit(1)
print("aium-ctl applet fast-path checks passed")
