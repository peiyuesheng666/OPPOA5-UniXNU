#!/usr/bin/env python3
"""Offline sanity checks for the PBAM00 SDM450 Adreno 506 DT description."""
from pathlib import Path
import re, sys

path = Path(sys.argv[1] if len(sys.argv) > 1 else "out/fdt-analysis/runtime-fdt.dts")
text = path.read_text(encoding="utf-8")

def node(name):
    marker = text.index(name)
    end = text.find("\n\t\t};", marker)
    return text[marker:end]

gpu = node("qcom,kgsl-3d0@1c00000")
smmu = node("arm,smmu-kgsl@1c40000")
gcc = node("qcom,gcc-gfx@1800000")
assert 'qcom,chipid = <0x5000600>;' in gpu
assert 'reg = <0x1c00000 0x40000>;' in gpu
assert 'reg = <0x1c40000 0x10000>;' in smmu
assert 'compatible = "qcom,gcc-gfx-sdm450";' in gcc
assert 'reg = <0x1800000 0x80000>;' in gcc
assert 'regulator-name = "gdsc_oxili_gx";' in text
assert 'regulator-name = "gdsc_oxili_cx";' in text
assert 'qcom,skip-init;' in smmu
print("ADRENO_DT_OK chipid=0x5000600 gpu=0x1c00000+0x40000 smmu=0x1c40000+0x10000 gcc=0x1800000+0x80000")
