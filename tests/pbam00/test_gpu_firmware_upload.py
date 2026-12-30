#!/usr/bin/env python3
"""Exercise production console/upload/VFS code with host mocks, never a phone."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]

class GpuFirmwareUploadTests(unittest.TestCase):
    def test_production_upload_and_console(self):
        source = (ROOT/'drivers/pbam00/iokit/Kernel/PbamUsbSerial.cpp').read_text()
        parsers = source[source.index('static bool str_eq('):source.index('static bool parse_u32_dec(')]
        begin = source.index('static void handle_gpu_firmware(')
        # Keep this extraction scoped to the firmware command. Later console
        # diagnostics have their own production dependencies and test harnesses.
        handler = source[begin:source.index('// --- Explicit allocator-header diagnostic', begin)]
        code = '#include "'+str(ROOT/'tests/pbam00/adreno_firmware_upload.cpp')+'"\n'+parsers+handler
        with tempfile.TemporaryDirectory(prefix='gpu-upload-', dir=os.environ.get('TMPDIR')) as tmp:
            cpp, exe = Path(tmp)/'upload.cpp', Path(tmp)/'upload'
            cpp.write_text(code)
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                '-Wno-deprecated-declarations', '-fsanitize=address,undefined',
                '-fno-omit-frame-pointer', '-g', str(cpp), '-lcrypto', '-o', str(exe)], check=True)
            args = [str(exe)]
            folder = os.environ.get('PBAM_ADRENO_LOCAL_FIRMWARE')
            if folder:
                args += [str(Path(folder)/n) for n in ('a530_pm4.fw', 'a530_pfp.fw')]
            subprocess.run(args, check=True)
        self.assertIn('str_eq(tok[1], "fw")) handle_gpu_firmware(tok, nt)', source)

if __name__ == '__main__':
    unittest.main()
