#!/usr/bin/env bash
# Publish GitHub release assets without ever overwriting a published release.
#
# usage:
#   scripts/publish-release.sh --check <tag>
#   scripts/publish-release.sh <tag> <asset>...
#
# Behaviour:
#   * no release for <tag> yet      -> create it for the existing tag (never
#                                      creates tags, --verify-tag) with assets
#   * draft release, no assets      -> upload assets to the draft
#   * published release, any assets -> refuse with exit 1 (a new fix/version
#                                      must be released as a new SemVer tag;
#                                      existing SHA256SUMS/signature are never
#                                      clobbered)
#
# `--check <tag>` performs only the refusal check (exit 0 = safe to publish,
# exit 1 = already published) and is used as an early guard in the workflow.
set -euo pipefail

usage() {
  echo "usage: $0 --check <tag> | <tag> <asset>..." >&2
  exit 2
}

release_state() {
  # Prints "<isDraft> <asset_count>" for an existing release; returns 1 when
  # no release exists for the tag.
  gh release view "$1" --json isDraft,assets --jq '"\(.isDraft) \(.assets | length)"' 2>/dev/null
}

is_publishable() {
  # $1 = state string; returns 0 only for a draft release without assets.
  local draft count
  read -r draft count <<< "$1"
  [ "$draft" = "true" ] && [ "$count" = "0" ]
}

if [ "$#" -lt 1 ]; then
  usage
fi

if [ "$1" = "--check" ]; then
  [ "$#" -eq 2 ] || usage
  TAG="$2"
  case "$TAG" in
    v*) ;;
    *) echo "error: tag '$TAG' must start with 'v'" >&2; exit 2 ;;
  esac
  if STATE=$(release_state "$TAG") && [ -n "$STATE" ]; then
    if is_publishable "$STATE"; then
      echo "ok: draft release $TAG has no assets yet"
      exit 0
    fi
    echo "error: release $TAG already exists with published assets ($STATE); refusing to overwrite. Publish a new SemVer tag instead." >&2
    exit 1
  fi
  echo "ok: no release exists for $TAG"
  exit 0
fi

TAG="$1"
shift
[ "$#" -ge 1 ] || usage
case "$TAG" in
  v*) ;;
  *) echo "error: tag '$TAG' must start with 'v'" >&2; exit 2 ;;
esac
for asset in "$@"; do
  if [ ! -s "$asset" ]; then
    echo "error: asset missing or empty: $asset" >&2
    exit 2
  fi
done

NOTES_FILE="${NOTES_FILE:-CHANGELOG.md}"

if STATE=$(release_state "$TAG") && [ -n "$STATE" ]; then
  if ! is_publishable "$STATE"; then
    echo "error: release $TAG already exists with published assets ($STATE); refusing to overwrite. Publish a new SemVer tag instead." >&2
    exit 1
  fi
  gh release upload "$TAG" "$@"
  exit 0
fi

gh release create "$TAG" "$@" \
  --verify-tag \
  --title "AI Usage Monitor $TAG" \
  --notes-file "$NOTES_FILE"
