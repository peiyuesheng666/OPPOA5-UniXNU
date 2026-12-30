#!/usr/bin/env python3
"""Exercise the production GPU staging command with vnode/IOKit mocks.

PBAM_ADRENO_LOCAL_FIRMWARE optionally supplies the previously pinned local PM4
and PFP inputs. Never embeds or publishes their bytes. Without them only loader
rejections run; neither mode proves real XNU allocation or GPU execution.
"""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class GpuStageTests(unittest.TestCase):
    def test_production_command_and_loader(self):
        source = (ROOT / 'drivers/pbam00/iokit/Kernel/PbamUsbSerial.cpp').read_text()
        begin = source.index('static void stage_gpu_memory(void) {')
        end = source.index('\n// Protocol lines fit', begin)
        code = '#include "' + str(ROOT / 'tests/pbam00/adreno_firmware_file.cpp') + '"\n'
        code += source[begin:end]
        with tempfile.TemporaryDirectory(prefix='gpu-stage-', dir=os.environ.get('TMPDIR')) as tmp:
            cpp, binary = Path(tmp) / 'stage.cpp', Path(tmp) / 'stage'
            cpp.write_text(code)
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-Wno-deprecated-declarations', '-fsanitize=address,undefined',
                            '-fno-omit-frame-pointer', '-g',
                            '-I' + str(ROOT / 'tests/pbam00/fakes/adreno_xnu'),
                            str(cpp), '-lcrypto', '-o', str(binary)], check=True)
            folder = os.environ.get('PBAM_ADRENO_LOCAL_FIRMWARE')
            inputs = [] if not folder else [str(Path(folder) / n) for n in ('a530_pm4.fw', 'a530_pfp.fw')]
            subprocess.run([str(binary), 'loader', *inputs], check=True)
            if inputs:
                cases = ['success', 'success16k', 'input-retry']
                cases += [f'{kind}-{n}' for kind in ('alloc', 'prepare', 'flush') for n in range(1, 6)]
                for case in cases:
                    subprocess.run([str(binary), case, *inputs], check=True)
            else:
                print('LOCAL_INPUT_SUCCESS_CASES_NOT_RUN: set PBAM_ADRENO_LOCAL_FIRMWARE for pinned inputs')
        self.assertIn('nt == 2 && str_eq(tok[1], "stage")', source)
        self.assertIn('usage: gpu [stage|smem|smd|fw <op>]', source)


if __name__ == '__main__':
    unittest.main()
