#!/usr/bin/env python3
"""Current PBAM00 PE handler/core with host register arrays, not live IRQs."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
IRQ = ROOT / 'drivers/pbam00/pexpert/arm/pbam00_irq'

class XnuSgiDispatchTests(unittest.TestCase):
    def test_only_successfully_eoid_sgi0_reaches_cpu_signal(self):
        with tempfile.TemporaryDirectory(prefix='pbam-sgi-', dir=os.environ.get('TMPDIR')) as tmp:
            target = Path(tmp)
            # Preserve all production C branches. Host cannot execute ARM
            # barriers/system-register/measurement assembly. This adaptation
            # establishes no hardware ordering or timing semantics.
            source = (IRQ / 'xnu_irq_adapter.inc').read_text()
            source, count = re.subn(r'__asm__\s+volatile\s*\(.*?\);', '(void)0;', source, flags=re.S)
            self.assertEqual(count, 11, 'Review every changed ARM assembly site')
            # Translate the two Mach-O data section names for host ELF only.
            self.assertEqual(source.count('section("__DATA,__data")'), 2)
            source = source.replace('section("__DATA,__data")', 'section(".data")')
            (target / 'xnu_irq_adapter.inc').write_text(source)
            exe = str(target / 'sgi-dispatch')
            subprocess.run(['gcc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-variable', '-Wno-unused-function',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-g', '-fno-pie', '-no-pie', '-I'+str(target), '-I'+str(IRQ),
                            str(ROOT / 'tests/pbam00/xnu_sgi_dispatch.c'), '-o', exe], check=True)
            subprocess.run([exe], check=True)

if __name__ == '__main__': unittest.main()
