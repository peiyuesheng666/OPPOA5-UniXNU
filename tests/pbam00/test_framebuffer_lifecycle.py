"""Execute the production framebuffer client lifecycle in a host IOKit shim."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class FramebufferLifecycleTests(unittest.TestCase):
    def test_failed_open_and_final_release_remove_vbl_slots(self):
        source = (ROOT / 'drivers/pbam00/iokit/Kernel/PbamMobileFramebuffer.cpp').read_text()
        begin = source.index('class IOMobileFramebufferUserClient final')
        end = source.index('    IOReturn externalMethod(', begin)
        client = source[begin:end] + '};'
        begin = source.index('    IOReturn openClient(')
        end = source.index('\npublic:', begin)
        open_client = source[begin:end]
        harness = (ROOT / 'tests/pbam00/framebuffer_lifecycle.cpp').read_text()
        harness = harness.replace('PRODUCTION_CLIENT', client)
        harness = harness.replace('PRODUCTION_OPEN_CLIENT', open_client)
        scratch = Path(os.environ.get('PBAM_TMPDIR', '/root/pbam00-build/.tmp'))
        scratch.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='mfb-lifecycle-', dir=scratch) as tmp:
            work = Path(os.environ.get('PBAM_TEST_EVIDENCE', tmp))
            work.mkdir(parents=True, exist_ok=True)
            cpp = work / 'framebuffer-lifecycle.cpp'
            binary = work / 'framebuffer-lifecycle'
            cpp.write_text(harness)
            subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            '-fno-pie', '-no-pie', str(cpp), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    unittest.main()
