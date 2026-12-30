#!/usr/bin/env bash
set -euo pipefail

# Official UniXNU device packaging entrypoint for OPPO A5 (PBAM00).
# Usage: bash scripts/package.sh [--dry-run] [--restore]

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PATCH_FILE="$REPO_ROOT/patches/xnu/0001-pbam00-xnu-8792-v369.patch"
ADT_FILE="$REPO_ROOT/dts/pbam_iphonex.adt"
EXPECTED_PATCH_SHA="5ad02ff7fdb494505bd36cff1d74b27b073eb61aa240f24bb2436e6fd0652dbb"
EXPECTED_ADT_SHA="f4ce0d99f8e9913bae19158dc795970ca46b18c776a561e9b386552b9127042c"

DRY_RUN=0
RESTORE_ARG=""
for arg in "$@"; do
  case "$arg" in
    --dry-run) DRY_RUN=1 ;;
    --restore) RESTORE_ARG="--restore" ;;
    *) echo "Unknown argument: $arg" >&2; exit 2 ;;
  esac
done

[ -f "$REPO_ROOT/board.toml" ] || { echo "MISSING board.toml" >&2; exit 1; }
[ -f "$REPO_ROOT/porting.toml" ] || { echo "MISSING porting.toml" >&2; exit 1; }
[ -f "$PATCH_FILE" ] || { echo "MISSING $PATCH_FILE" >&2; exit 1; }
[ -f "$ADT_FILE" ] || { echo "MISSING $ADT_FILE" >&2; exit 1; }

P_SHA="$(sha256sum "$PATCH_FILE" | awk '{print $1}')"
A_SHA="$(sha256sum "$ADT_FILE" | awk '{print $1}')"
[ "$P_SHA" = "$EXPECTED_PATCH_SHA" ] || { echo "PATCH SHA256 mismatch: $P_SHA" >&2; exit 1; }
[ "$A_SHA" = "$EXPECTED_ADT_SHA" ] || { echo "ADT SHA256 mismatch: $A_SHA" >&2; exit 1; }

for py in \
  scripts/pbam00/rebuild.py \
  scripts/pbam00/v360_prelink.py \
  scripts/pbam00/patch_a53_843419.py \
  scripts/pbam00/gen_v28_stubs.py \
  scripts/pbam00/pack_v49_5kext.py \
  scripts/pbam00/sync_audit_package.py \
  scripts/pbam00/audit_candidate.py \
  scripts/pbam00/v369_step1_all.py \
  scripts/pbam00/single_boot_v369_win.py \
  scripts/pbam00/usb_serial_monitor_win.py \
  scripts/pbam00/usb_cmd_win.py; do
  [ -f "$REPO_ROOT/$py" ] || { echo "MISSING $py" >&2; exit 1; }
  python3 -m py_compile "$REPO_ROOT/$py"
done

if [ "$DRY_RUN" = "1" ]; then
  echo "PACKAGE_DRY_RUN_OK"
  echo "  board:        pbam00 (SDM450, ios-16.3-20D47, XNU 8792.81.2)"
  echo "  patch_sha256: $P_SHA"
  echo "  adt_sha256:   $A_SHA"
  echo "  scripts:      all 11 Python scripts compiled OK"
  echo "  command:      bash scripts/reproduce_v369.sh ${RESTORE_ARG}"
  exit 0
fi

exec bash "$REPO_ROOT/scripts/reproduce_v369.sh" $RESTORE_ARG
