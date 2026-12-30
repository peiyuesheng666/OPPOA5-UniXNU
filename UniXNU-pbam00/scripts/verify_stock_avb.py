"""Verify pinned stock boot with existing AOSP avbtool, without modifying it.

A descriptor references boot.img by partition name. Always inspect an isolated
copy with that exact name; otherwise avbtool may fail before checking its hash.
No metadata creation, signing, key extraction, devices or security-state edits.
"""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from a35_image import STOCK_SHA, avb_metadata, sha

AVBTOOL_SHA = "72e5fa043f7627a6d1c60d3ea37f22b1f5e0a4affc208372990e9007020b704b"


def verify_stock(source, tool):
    source, tool = Path(source), Path(tool)
    original = source.read_bytes()
    if sha(original) != STOCK_SHA:
        raise ValueError("not the pinned A35 stock boot")
    if sha(tool.read_bytes()) != AVBTOOL_SHA:
        raise ValueError("avbtool does not match the audited local tool")
    metadata = avb_metadata(original)
    if metadata is None:
        raise ValueError("expected stock AVB metadata")
    with tempfile.TemporaryDirectory(prefix="pbam-stock-avb-") as tmp:
        copy = Path(tmp) / "boot.img"
        copy.write_bytes(original)
        command = [sys.executable, str(tool.resolve()), "verify_image", "--image", str(copy)]
        proc = subprocess.run(command, capture_output=True, timeout=90)
        sys.stdout.buffer.write(proc.stdout)
        sys.stdout.buffer.flush()
        sys.stderr.buffer.write(proc.stderr)
        sys.stderr.buffer.flush()
        if sha(source.read_bytes()) != STOCK_SHA or sha(copy.read_bytes()) != STOCK_SHA:
            raise RuntimeError("unexpected source or inspection-copy mutation")
        proc.check_returncode()
    return dict(source=str(source), source_sha256=STOCK_SHA,
                tool_sha256=AVBTOOL_SHA,
                embedded_metadata=metadata,
                descriptor_integrity_verified=True,
                authenticated=False,
                device_acceptance_verified=False,
                runtime_verified=False,
                scope="pinned stock boot descriptor integrity only; not device trust-chain validation")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--avbtool", type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(verify_stock(args.source, args.avbtool), indent=2))


if __name__ == "__main__":
    main()
