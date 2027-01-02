#!/usr/bin/env python3
"""Create the deterministic source tarball referenced by packaging/arch/PKGBUILD.

usage: scripts/make-source-tarball.py [<commit-ish>] <output.tar>

The archive is built purely from the git tree of the given commit (default
HEAD) with fixed metadata (mtime 0, uid/gid 0, root ownership) and sorted
entries, prefixed with AI-Usage-Monitor-<version>/. It does not depend on the
commit timestamp, the git version or local file timestamps, so the same tree
always produces the same bytes (and therefore the same SHA-256) on every
machine. packaging/arch/PKGBUILD is excluded because it stores the checksum of
this tarball.
"""
import io
import subprocess
import sys
import tarfile
from pathlib import Path

EXCLUDED = {"packaging/arch/PKGBUILD"}
ROOT = Path(__file__).resolve().parent.parent


def git(*args):
    result = subprocess.run(
        ["git", "-C", str(ROOT), *args],
        check=True,
        capture_output=True,
    )
    return result.stdout


def version_from_cmake():
    text = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    for line in text.splitlines():
        if line.startswith("project(AIUsageMonitor VERSION "):
            parts = line.split()
            return parts[2]
    raise SystemExit("error: could not read project version from CMakeLists.txt")


def main(argv):
    if len(argv) == 2:
        ref, out = "HEAD", argv[1]
    elif len(argv) == 3:
        ref, out = argv[1], argv[2]
    else:
        print("usage: scripts/make-source-tarball.py [<commit-ish>] <output.tar>", file=sys.stderr)
        return 2

    version = version_from_cmake()
    resolved = git("rev-parse", "--verify", ref).decode().strip()
    kind = git("cat-file", "-t", resolved).decode().strip()
    if kind == "commit":
        label = f"commit {resolved}"
    else:
        label = f"{kind} {resolved}"
    listing = git("ls-tree", "-r", "-z", resolved)

    entries = []
    for record in listing.split(b"\0"):
        if not record:
            continue
        meta, path = record.split(b"\t", 1)
        mode, kind, sha = meta.decode().split()
        rel = path.decode("utf-8")
        if kind != "blob" or rel in EXCLUDED:
            continue
        entries.append((rel, mode, sha))
    entries.sort(key=lambda item: item[0])

    out_path = Path(out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    prefix = f"AI-Usage-Monitor-{version}/"

    with open(out_path, "wb") as fh:
        with tarfile.open(fileobj=fh, mode="w", format=tarfile.PAX_FORMAT) as tar:
            for rel, mode, sha in entries:
                data = git("cat-file", "blob", sha)
                info = tarfile.TarInfo(prefix + rel)
                info.size = len(data)
                info.mtime = 0
                info.uid = info.gid = 0
                info.uname = info.gname = ""
                info.mode = 0o755 if mode == "100755" else 0o644
                tar.addfile(info, io.BytesIO(data))

    print(f"wrote {out} (AI-Usage-Monitor-{version}, {label})")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
