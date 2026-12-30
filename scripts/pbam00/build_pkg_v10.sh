#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
TMP=${PBAM_TMPDIR:-/root/pbam00-build/.tmp}
mkdir -p "$TMP"
cd "$ROOT" || exit 1
python3 -m py_compile UniXNU-pbam00/scripts/stage_phone_stream_loader.py || exit 1
python3 UniXNU-pbam00/scripts/build_carrier_image_chain.py --sparse-loader --fresh-dxe-stack --fresh-carrier-context --retire-cpu-roots --uefi-arena-64m --stream-kernel-experiment --phone-stream-xnu > "$TMP/build_v10.log" 2>&1
BRC=$?
echo "BUILD_RC=$BRC"
CHAIN=$(grep '^EVIDENCE' "$TMP/build_v10.log" | awk '{print $2}')
echo "CHAIN=$CHAIN"
[ "$BRC" = "0" ] && [ -n "$CHAIN" ] || { tail -n 25 "$TMP/build_v10.log"; exit 1; }
PBAM_CUSTOM_SPARSE_BIN="$TMP/live-v1/sparse-packed.bin" python3 UniXNU-pbam00/scripts/assemble_carrier_image_data.py "$CHAIN" > "$TMP/asm_v10.log" 2>&1
ARC=$?
echo "ASM_RC=$ARC"
DATA=$(grep '^EVIDENCE' "$TMP/asm_v10.log" | awk '{print $2}')
echo "DATA=$DATA"
[ "$ARC" = "0" ] && [ -n "$DATA" ] || { tail -n 25 "$TMP/asm_v10.log"; exit 1; }
python3 UniXNU-pbam00/scripts/package_phone_stream_probe.py --chain "$CHAIN" --data "$DATA" --allow-xnu > "$TMP/pkg_v10.log" 2>&1
PRC=$?
echo "PKG_RC=$PRC"
grep -E '"status"|"nonce"|boot_sha256|candidate_path|EVIDENCE|error' "$TMP/pkg_v10.log"
exit "$PRC"
