#!/usr/bin/env python3
"""Compile the production GPU console function against strict MMIO mocks.

This checks the register-read boundary and output, not hardware accessibility,
power sequencing, register values, or XNU/GPU execution.
"""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class GpuConsoleTests(unittest.TestCase):
    def test_production_power_snapshot(self):
        source = (ROOT / 'drivers/pbam00/iokit/Kernel/PbamUsbSerial.cpp').read_text()
        begin = source.index('static void emit_gpu_power(void) {')
        end = source.index('\nstatic void emit_dslot(void)', begin)
        function = source[begin:end]
        harness = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
using vm_offset_t = uintptr_t;
static bool mapAllowed = false;
static unsigned maps = 0;
static std::vector<uint32_t> offsets;
static std::string output;
static vm_offset_t ml_io_map(vm_offset_t pa, size_t length) {
    assert(pa == 0x01859000u && length == 4096);
    ++maps;
    return mapAllowed ? 0x100000u : 0;
}
static uint32_t rd32(vm_offset_t base, uint32_t offset) {
    assert(base == 0x100000u);
    // The permitted list comes independently from the pinned board sources.
    const uint32_t allowed[] = {0x1c,0x4c,0x20,0x28,0x34,0x30,0x40,0x44,0,4};
    assert(offsets.size() < 10 && offset == allowed[offsets.size()]);
    offsets.push_back(offset);
    return 0x12340000u | offset;
}
static void pbam_usb_puts(const char *text) { output += text; }
'''
        harness += function + r'''
int main() {
    emit_gpu_power();
    assert(maps == 1 && offsets.empty());
    assert(output == "[GPU-PWR] GCC graphics mapping failed; execution=unverified\n");
    mapAllowed = true;
    output.clear();
    emit_gpu_power();
    assert(maps == 2 && offsets.size() == 10);
    const char *names[] = {"gx_gdsc","cx_gdsc","core_cbcr","iface_cbcr",
        "mem_iface_cbcr","alt_mem_iface_cbcr","timer_cbcr","aon_cbcr",
        "root_cmd","root_cfg"};
    for (unsigned i = 0; i < 10; ++i) {
        char expected[112];
        snprintf(expected, sizeof(expected), "[GPU-PWR] %s off=0x%03x raw=0x%08x\n",
                 names[i], offsets[i], 0x12340000u | offsets[i]);
        assert(output.find(expected) != std::string::npos);
    }
    assert(output.find("read_only=1 execution=unverified") != std::string::npos);
    offsets.clear(); output.clear();
    emit_gpu_power();
    assert(maps == 2 && offsets.size() == 10);  // Retain the mapping, resample values.
    puts("PASS production GPU console MMIO mock: map failure, separate exact GCC page, ten reads, raw diagnostics, retained mapping; NO real MMIO/GPU execution");
}
'''
        with tempfile.TemporaryDirectory(prefix='gpu-console-', dir=os.environ.get('TMPDIR')) as tmp:
            cpp = Path(tmp) / 'power.cpp'
            binary = Path(tmp) / 'power'
            cpp.write_text(harness)
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            str(cpp), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)
        self.assertIn('str_eq(tok[0], "gpu")', source)
        self.assertIn('read GCC graphics power/clock state only', source)


if __name__ == '__main__':
    unittest.main()
