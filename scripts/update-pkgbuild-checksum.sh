#!/usr/bin/env bash
# Update sha256sums in packaging/arch/PKGBUILD to the checksum of the
# deterministic source tarball of a commit (default: the staged index).
#
# usage: scripts/update-pkgbuild-checksum.sh [<commit-ish>]
#
# Run it after staging every change for a release, then commit the updated
# PKGBUILD. Because packaging/arch/PKGBUILD is export-ignored (see
# .gitattributes), the tarball checksum does not change when only PKGBUILD is
# edited, so the stored checksum matches the final commit/tag.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
PKGBUILD="$ROOT/packaging/arch/PKGBUILD"

if [ "$#" -gt 1 ]; then
  echo "usage: $0 [<commit-ish>]" >&2
  exit 2
fi

if [ "$#" -eq 1 ]; then
  REF="$1"
else
  REF=$(git -C "$ROOT" write-tree)
fi

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
python3 "$ROOT/scripts/make-source-tarball.py" "$REF" "$TMP/source.tar" >/dev/null
SUM=$(sha256sum "$TMP/source.tar" | cut -d' ' -f1)

python3 - "$PKGBUILD" "$SUM" <<'PY'
import re
import sys
from pathlib import Path

path = Path(sys.argv[1])
digest = sys.argv[2]
text = path.read_text(encoding="utf-8")
pattern = re.compile(r"^sha256sums=\(.*\)$", re.M)
if not pattern.search(text):
    raise SystemExit(f"{path}: sha256sums= line not found")
updated = pattern.sub(f"sha256sums=('{digest}')", text, count=1)
path.write_text(updated, encoding="utf-8")
print(f"{path}: sha256sums=('{digest}')")
PY
