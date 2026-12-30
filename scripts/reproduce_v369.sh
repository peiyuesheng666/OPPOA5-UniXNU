#!/usr/bin/env bash
set -euo pipefail

# Reproduce the PBAM00 v369 offline build, prelink, vtable audit, package, and byte-identity check.
# Usage: bash scripts/reproduce_v369.sh [--restore]

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export PBAM_TMPDIR="${PBAM_TMPDIR:-/root/pbam00-build/.tmp}"
export PBAM_XNU_DEPS="${PBAM_XNU_DEPS:-/root/oppo-a5-ios/xnu-deps}"
export PBAM_VERSION_TAG="${PBAM_VERSION_TAG:-v369}"

if [ "${1:-}" = "--restore" ]; then
  RESTORE_DIR="${PBAM_XNU_SRC:-/root/pbam00-build/ios16-board-live-v1-restored}"
  bash "$REPO_ROOT/scripts/restore_xnu_v369.sh" "$RESTORE_DIR" "${PBAM_BASE_XNU:-/root/pbam00-build/xnu-19c3b8c28c31cb8130e034cfb5df6bf9ba342d90}"
  export PBAM_XNU_SRC="$RESTORE_DIR"
fi

export PBAM_XNU_SRC="${PBAM_XNU_SRC:-/root/pbam00-build/ios16-board-live-v1}"
mkdir -p "$PBAM_TMPDIR"
exec python3 "$REPO_ROOT/scripts/pbam00/v369_step1_all.py"
