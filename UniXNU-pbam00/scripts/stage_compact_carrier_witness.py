"""A separate v2 pattern; all v1 diagnostics and hardware guard remain unchanged."""
from pathlib import Path
from stage_carrier_load_witness import stage as original_stage
from stage_guard_epoch_profile import PKG
from carrier_load_witness_compact import staged_sources, PROFILE

def stage(workspace):
    m = original_stage(workspace)
    ws = Path(workspace)
    core = ws / PKG / 'Library/MemoryMapLib/CarrierLoadWitness.c'
    native = ws / 'BootShim/CarrierLoadWitnessNative.h'
    c, h = staged_sources(core.read_text(), native.read_text())
    core.write_text(c)
    native.write_text(h)
    m.update(profile=PROFILE, pattern_version=2, word_stride=1,
             full_word_address_injective=True, changes_hardware_guard=False)
    return m
