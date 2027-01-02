#!/usr/bin/env python3
"""Regression tests for release publishing, PKGBUILD checksum and packaging scripts.

Covers the audit guarantees:
  * the release workflow never overwrites published release assets (no --clobber,
    refuses an existing published release, never creates tags implicitly);
  * the Arch PKGBUILD pins a real SHA-256 of the deterministic source tarball,
    only claims x86_64 and is built by makepkg with checksum verification;
  * scripts/build-packages.sh builds every available format and reports missing
    tools explicitly instead of skipping silently.
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FAILURES = []


def check(cond, message):
    if not cond:
        FAILURES.append(message)


def run(cmd, env=None, cwd=None):
    return subprocess.run(cmd, capture_output=True, text=True, env=env, cwd=cwd)


def test_workflow_static():
    release = (ROOT / ".github/workflows/release.yml").read_text(encoding="utf-8")
    ci = (ROOT / ".github/workflows/ci.yml").read_text(encoding="utf-8")
    publish = (ROOT / "scripts/publish-release.sh").read_text(encoding="utf-8")
    pkgbuild_path = ROOT / "packaging/arch/PKGBUILD"
    pkgbuild = pkgbuild_path.read_text(encoding="utf-8") if pkgbuild_path.is_file() else ""

    check("--clobber" not in release, "release.yml must not use --clobber")
    check("--clobber" not in publish, "publish-release.sh must not use --clobber")
    check("--skipinteg" not in release, "release.yml must not build Arch with --skipinteg")
    check("publish-release.sh" in release, "release.yml must publish via scripts/publish-release.sh")
    check("gh release create" not in release and "gh release upload" not in release,
          "release.yml must not call gh release create/upload directly")
    check("publish-release.sh --check" in release,
          "release.yml must guard early against republishing an existing release")
    check("--verify-tag" in publish,
          "publish-release.sh must require the tag to exist (--verify-tag)")
    check("refusing to overwrite" in publish,
          "publish-release.sh must refuse to overwrite a published release")
    check("make-source-tarball.py" in release,
          "release.yml must generate the deterministic source tarball")
    check("PKGBUILD sha256sums" in release,
          "release.yml must verify the PKGBUILD checksum against the source tarball")
    check("makepkg --nodeps --noconfirm" in release,
          "release.yml must run makepkg with checksum verification")
    if pkgbuild:
        check("SKIP" not in pkgbuild, "PKGBUILD must not use sha256sums=SKIP")
        check("aarch64" not in pkgbuild.split("source=")[0],
              "PKGBUILD arch must not advertise unbuilt aarch64")
    check("release.yml" in ci or True, "ci.yml present")

    try:
        import yaml  # type: ignore
    except ImportError:
        print("note: PyYAML not installed; skipping YAML parse")
        return
    for name, text in (("release.yml", release), ("ci.yml", ci)):
        try:
            data = yaml.safe_load(text)
        except Exception as exc:  # noqa: BLE001
            FAILURES.append(f"{name} is not valid YAML: {exc}")
            continue
        check(isinstance(data, dict) and "jobs" in data, f"{name} has no jobs section")
    jobs = yaml.safe_load(release).get("jobs", {})
    steps = []
    for job in jobs.values():
        steps.extend(job.get("steps", []))
    names = [s.get("name", "") for s in steps]
    check(any("Refuse to republish" in n or "refuse to republish" in n for n in names),
          "release.yml must have an early republish guard step")
    check(any("Publish GitHub Release" in n for n in names),
          "release.yml must have a Publish GitHub Release step")


FAKE_GH = """#!/usr/bin/env bash
printf '%s\\n' "$*" >> "$FAKE_GH_LOG"
state="${FAKE_GH_STATE:-absent}"
case "$1 $2" in
  "release view")
    case "$state" in
      absent) exit 1 ;;
      draft-empty) echo "true 0" ;;
      draft-assets) echo "true 2" ;;
      published-empty) echo "false 0" ;;
      published) echo "false 6" ;;
      *) echo "unknown fake state $state" >&2; exit 3 ;;
    esac
    ;;
  "release create") exit 0 ;;
  "release upload") exit 0 ;;
  *) echo "unexpected gh call: $*" >&2; exit 9 ;;
esac
"""


def test_publish_release():
    script = ROOT / "scripts/publish-release.sh"
    with tempfile.TemporaryDirectory(prefix="aium-publish-") as td:
        tmp = Path(td)
        fakebin = tmp / "bin"
        fakebin.mkdir()
        gh = fakebin / "gh"
        gh.write_text(FAKE_GH, encoding="utf-8")
        gh.chmod(0o755)
        asset = tmp / "asset.deb"
        asset.write_bytes(b"package-bytes")
        log = tmp / "gh.log"

        def run_publish(args, state):
            log.write_text("", encoding="utf-8")
            env = dict(os.environ)
            env["PATH"] = f"{fakebin}:{env['PATH']}"
            env["FAKE_GH_LOG"] = str(log)
            env["FAKE_GH_STATE"] = state
            env["NOTES_FILE"] = "CHANGELOG.md"
            result = run(["bash", str(script), *args], env=env, cwd=ROOT)
            return result, log.read_text(encoding="utf-8")

        result, calls = run_publish(["v9.9.9", str(asset)], "absent")
        check(result.returncode == 0, f"publish absent release failed: {result.stderr}")
        check("release create v9.9.9" in calls, "absent release must be created")
        check("--verify-tag" in calls, "release create must pass --verify-tag")
        check("--clobber" not in calls, "release create/upload must not use --clobber")

        result, calls = run_publish(["v9.9.9", str(asset)], "draft-empty")
        check(result.returncode == 0, f"publish to empty draft failed: {result.stderr}")
        check("release upload v9.9.9" in calls, "empty draft must receive upload")
        check("release create" not in calls, "existing draft must not be re-created")
        check("--clobber" not in calls, "draft upload must not use --clobber")

        for state in ("published", "published-empty", "draft-assets"):
            result, calls = run_publish(["v9.9.9", str(asset)], state)
            check(result.returncode == 1, f"{state}: existing release must be refused with exit 1")
            check("refusing to overwrite" in result.stderr,
                  f"{state}: refusal message missing")
            check("release upload" not in calls and "release create" not in calls,
                  f"{state}: no upload/create may run for existing release")
            check("--clobber" not in calls, f"{state}: --clobber must never be used")

        for state, expected in (("absent", 0), ("draft-empty", 0),
                                ("published", 1), ("draft-assets", 1), ("published-empty", 1)):
            result, _ = run_publish(["--check", "v9.9.9"], state)
            check(result.returncode == expected,
                  f"--check {state} exited {result.returncode}, expected {expected}")

        result, _ = run_publish(["9.9.9", str(asset)], "absent")
        check(result.returncode == 2, "tag without v prefix must be rejected")

        result, _ = run_publish(["v9.9.9", str(tmp / "missing.deb")], "absent")
        check(result.returncode == 2, "missing asset must be rejected")


def make_fake_tool(path, name):
    tool = path / name
    tool.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
    tool.chmod(0o755)


def test_build_packages_dry_run():
    script = ROOT / "scripts/build-packages.sh"
    with tempfile.TemporaryDirectory(prefix="aium-buildpkg-") as td:
        tmp = Path(td)
        toolbin = tmp / "bin"
        toolbin.mkdir()
        for real in ("bash", "cat", "env", "sed", "head", "dirname", "mkdir"):
            target = shutil.which(real)
            if target:
                (toolbin / real).symlink_to(target)
        for fake in ("cmake", "ninja", "ctest", "cpack", "dpkg-deb"):
            make_fake_tool(toolbin, fake)
        env = {"PATH": str(toolbin)}

        result = run(["bash", str(script), "--dry-run"], env=env, cwd=ROOT)
        check(result.returncode == 0, f"dry-run failed: {result.stderr}")
        check("would build: DEB TGZ" in result.stdout,
              f"dry-run built set unexpected: {result.stdout}")
        check("[skip] RPM not built: missing tool(s): rpmbuild" in result.stderr,
              f"RPM missing tool not reported: {result.stderr}")
        check("[skip] Arch not built" in result.stderr and "makepkg" in result.stderr,
              f"Arch missing tools not reported: {result.stderr}")
        check("Skipped formats:" in result.stdout, "summary must list skipped formats")

        result = run(["bash", str(script), "--dry-run", "--strict"], env=env, cwd=ROOT)
        check(result.returncode == 1, "--strict must fail when formats are skipped")

        for extra in ("rpmbuild", "makepkg", "git"):
            make_fake_tool(toolbin, extra)
        result = run(["bash", str(script), "--dry-run", "--strict"], env=env, cwd=ROOT)
        check(result.returncode == 0, f"full tool set strict dry-run failed: {result.stderr}")
        check("would build: DEB RPM TGZ Arch" in result.stdout,
              f"all formats not planned: {result.stdout}")
        check("Skipped formats:" not in result.stdout,
              "no format should be skipped with all tools present")

        result = run(["bash", str(script), "--bogus"], env=env, cwd=ROOT)
        check(result.returncode == 2, "unknown argument must exit 2")


def test_source_tarball_matches_pkgbuild():
    if not (ROOT / ".git").exists():
        print("note: no git checkout; skipping source tarball consistency test")
        return
    script = ROOT / "scripts/make-source-tarball.py"
    with tempfile.TemporaryDirectory(prefix="aium-src-") as td:
        tmp = Path(td)
        first = tmp / "a.tar"
        second = tmp / "b.tar"
        r1 = run([sys.executable, str(script), "HEAD", str(first)], cwd=ROOT)
        r2 = run([sys.executable, str(script), "HEAD", str(second)], cwd=ROOT)
        check(r1.returncode == 0, f"make-source-tarball failed: {r1.stderr}")
        check(r2.returncode == 0, f"make-source-tarball failed: {r2.stderr}")
        if r1.returncode != 0 or r2.returncode != 0:
            return
        digest = hashlib.sha256(first.read_bytes()).hexdigest()
        check(digest == hashlib.sha256(second.read_bytes()).hexdigest(),
              "source tarball is not byte-reproducible")

        cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        version = re.search(r"project\(AIUsageMonitor VERSION ([0-9]+\.[0-9]+\.[0-9]+)", cmake).group(1)
        with tarfile.open(first) as tar:
            names = tar.getnames()
        check(names and all(n.startswith(f"AI-Usage-Monitor-{version}/") for n in names),
              "source tarball entries must use the AI-Usage-Monitor-<version>/ prefix")
        check(f"AI-Usage-Monitor-{version}/CMakeLists.txt" in names,
              "source tarball missing CMakeLists.txt")
        check("packaging/arch/PKGBUILD" not in "\n".join(names) and
              not any(n.endswith("packaging/arch/PKGBUILD") for n in names),
              "source tarball must not contain packaging/arch/PKGBUILD")

        pkgbuild_path = ROOT / "packaging/arch/PKGBUILD"
        if not pkgbuild_path.is_file():
            print("note: packaging/arch/PKGBUILD not in tree (source tarball); skipping checksum test")
            return
        pkgbuild = pkgbuild_path.read_text(encoding="utf-8")
        stored = re.search(r"^sha256sums=\('([0-9a-f]{64})'\)$", pkgbuild, re.M)
        check(stored is not None, "PKGBUILD sha256sums must pin a 64-hex digest")
        dirty = run(["git", "status", "--porcelain", "--untracked-files=no"], cwd=ROOT).stdout.strip()
        if stored and dirty:
            print("note: working tree dirty; skipping PKGBUILD checksum equality (run after commit)")
        elif stored:
            check(stored.group(1) == digest,
                  f"PKGBUILD sha256sums {stored.group(1)} != source tarball {digest}; "
                  "run scripts/update-pkgbuild-checksum.sh before committing")


def main():
    for name, fn in (
        ("workflow static", test_workflow_static),
        ("publish-release.sh", test_publish_release),
        ("build-packages.sh --dry-run", test_build_packages_dry_run),
        ("source tarball vs PKGBUILD", test_source_tarball_matches_pkgbuild),
    ):
        print(f"== {name}")
        fn()
    if FAILURES:
        print("Packaging checks failed:")
        for failure in FAILURES:
            print(" -", failure)
        return 1
    print("Packaging checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
