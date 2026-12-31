#!/usr/bin/env python3
"""Production GIC dispatch with an explicit retained SPI owner, host I/O only."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class OwnedSpiDispatchTests(unittest.TestCase):
    def test_bounded_service_before_eoi_and_unchanged_legacy_dispatch(self):
        with tempfile.TemporaryDirectory(prefix="pbam-owned-spi-",
                                         dir=os.environ.get("TMPDIR")) as tmp:
            exe = str(Path(tmp) / "owned-spi")
            subprocess.run([
                "gcc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                "-g", "-fno-pie", "-no-pie",
                str(ROOT / "tests/pbam00/gic_owned_spi.c"),
                str(ROOT / "drivers/pbam00/pexpert/arm/pbam00_irq/gicv2_irq.c"),
                "-o", exe,
            ], check=True)
            subprocess.run([exe], check=True)


if __name__ == "__main__":
    unittest.main()
