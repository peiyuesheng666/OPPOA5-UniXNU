#!/usr/bin/env bash
set -euo pipefail

# Restore the exact PBAM00 v369 XNU 8792.81.2 source tree from clean base XNU.
# Usage: bash scripts/restore_xnu_v369.sh [TARGET_DIR] [BASE_XNU_DIR]

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TARGET_DIR="${1:-/root/pbam00-build/ios16-board-live-v1-restored}"
BASE_DIR="${2:-/root/pbam00-build/xnu-19c3b8c28c31cb8130e034cfb5df6bf9ba342d90}"
PATCH_FILE="$REPO_ROOT/patches/xnu/0001-pbam00-xnu-8792-v369.patch"
EXPECTED_SHA="5ad02ff7fdb494505bd36cff1d74b27b073eb61aa240f24bb2436e6fd0652dbb"

if [ ! -d "$BASE_DIR" ]; then
  echo "ERROR: clean base XNU 8792.81.2 not found at: $BASE_DIR" >&2
  exit 1
fi
if [ ! -f "$PATCH_FILE" ]; then
  echo "ERROR: patch file missing: $PATCH_FILE" >&2
  exit 1
fi

ACTUAL_SHA="$(sha256sum "$PATCH_FILE" | awk '{print $1}')"
if [ "$ACTUAL_SHA" != "$EXPECTED_SHA" ]; then
  echo "ERROR: patch SHA256 mismatch: expected $EXPECTED_SHA, got $ACTUAL_SHA" >&2
  exit 1
fi

if [ -e "$TARGET_DIR" ]; then
  echo "ERROR: target directory already exists (refusing to overwrite): $TARGET_DIR" >&2
  exit 1
fi

mkdir -p "$(dirname "$TARGET_DIR")"
echo "Copying clean base XNU from $BASE_DIR -> $TARGET_DIR ..."
cp -a "$BASE_DIR" "$TARGET_DIR"
echo "Applying $PATCH_FILE ..."
(cd "$TARGET_DIR" && patch -p1 --batch --forward -s < "$PATCH_FILE")
echo "RESTORE_XNU_V369_OK target=$TARGET_DIR patch_sha256=$ACTUAL_SHA"
