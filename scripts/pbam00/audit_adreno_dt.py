#!/usr/bin/env python3
"""Offline sanity checks for the PBAM00 SDM450 Adreno 506 DT description."""
import argparse
from pathlib import Path
import subprocess


def audit(dtb):
    def get(node, prop, kind='x'):
        words = subprocess.check_output(
            ['fdtget', '-t', kind, dtb, node, prop], text=True).split()
        return words if kind == 's' else [int(word, 16) for word in words]

    def expect(node, prop, expected, kind='x'):
        actual = get(node, prop, kind)
        if actual != expected:
            raise ValueError(f'{node}:{prop}: {actual} != {expected}')

    gpu = '/soc/qcom,kgsl-3d0@1c00000'
    smmu = '/soc/arm,smmu-kgsl@1c40000'
    gcc = '/soc/qcom,gcc-gfx@1800000'
    expect('/', 'qcom,msm-id', [338, 0])
    expect(gpu, 'qcom,chipid', [0x05000600])
    expect(gpu, 'reg', [0x1c00000, 0x40000])
    expect(smmu, 'reg', [0x1c40000, 0x10000])
    expect(smmu, 'qcom,skip-init', [])
    expect(gcc, 'compatible', ['qcom,gcc-gfx-sdm450'], 's')
    expect(gcc, 'reg', [0x1800000, 0x80000])
    expect(gcc, '#clock-cells', [1])
    provider, = get(gcc, 'phandle')
    # Qualcomm msm-clocks-8953.h IDs, not MMIO offsets or upstream clock indices.
    clocks = {'core_clk': 0x49a51fd9, 'iface_clk': 0xd15c8a00,
              'mem_iface_clk': 0x3edd69ad, 'alt_mem_iface_clk': 0x19922503,
              'rbbmtimer_clk': 0x1180db06, 'alwayson_clk': 0xae18e54d}
    expect(gpu, 'clock-names', list(clocks), 's')
    expect(gpu, 'clocks', [cell for spec in clocks.values() for cell in (provider, spec)])
    ldo = '/soc/ldo@185f000'
    expect(ldo, 'compatible', ['qcom,msm8953-gfx-ldo'], 's')
    supply, = get(ldo, 'phandle')
    expect(gcc, 'vdd_gfx-supply', [supply])
    for rail, prop, addr in [('gx', 'vdd-supply', 0x185901c), ('cx', 'vddcx-supply', 0x185904c)]:
        node = f'/soc/qcom,gdsc@{addr:x}'
        expect(node, 'regulator-name', ['gdsc_oxili_' + rail], 's')
        expect(node, 'reg', [addr, 4])
        handle, = get(node, 'phandle')
        expect(gpu, prop, [handle])
        if rail == 'gx':
            expect(node, 'clock-names', ['core_root_clk'], 's')
            expect(node, 'clocks', [provider, 0x917f76ef])
            expect(node, 'qcom,force-enable-root-clk', [])
            expect(node, 'parent-supply', [supply])
        else:
            expect(node, 'clock-names', ['core_clk'], 's')
            expect(node, 'clocks', [provider, clocks['core_clk']])
    print('DT only: SDM450 / A506, separate GPU and SMMU ranges, GX/CX supply links')
    for name, spec in clocks.items():
        print(f'{name}: GCC specifier {spec:#x}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dtb', type=Path)
    try:
        audit(parser.parse_args().dtb.resolve())
    except (ValueError, subprocess.CalledProcessError) as exc:
        parser.error(str(exc))
