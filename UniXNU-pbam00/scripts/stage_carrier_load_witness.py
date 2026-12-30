"""Isolated read-only source-pattern diagnostic; intentionally stops BEFORE FV copy."""
from pathlib import Path
import hashlib
from stage_guard_epoch_profile import ROOT,PKG
from carrier_load_witness import ranges,c_header

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def stage(workspace):
 ws=Path(workspace).resolve()
 if ws==Path('/root/pbam00-build') or not ws.is_relative_to(Path('/root/pbam00-build')):raise ValueError('private workspace')
 prep=ws/'BootShim/board_prepare.c';t=prep.read_text()
 if 'PBAM_CARRIER_LOAD_WITNESS' in t or 'PbamObserveCarrierImageSource' not in t:raise ValueError('fresh expanded profile required')
 src=ROOT/'uefi-pbam00';lib=ws/PKG/'Library/MemoryMapLib'
 for n in ['CarrierLoadWitness.h','CarrierLoadWitness.c']:(lib/n).write_bytes((src/PKG/'Library/MemoryMapLib'/n).read_bytes())
 (ws/'BootShim/CarrierLoadWitnessNative.h').write_bytes((src/'BootShim/CarrierLoadWitnessNative.h').read_bytes())
 spans=ranges(ROOT);(lib/'CarrierLoadWitnessRanges.h').write_text(c_header(spans))
 anchor='extern unsigned char _start[], stack_top[], payload_start[], payload_end[];'
 assert t.count(anchor)==1;t=t.replace(anchor,'#include "CarrierLoadWitnessNative.h"\n'+anchor)
 # Validated source observer above this anchor completed; no display writes or
 # FV/SEC/DXE dispatch below this point are reachable in the diagnostic.
 anchor='    PbamMarkerCapture marker;';assert t.count(anchor)==1
 t=t.replace(anchor,'    (void)PbamRunCarrierLoadWitness(dt,&image_source,marker_slot,marker_trace);\n    return 0; /* One-shot guard remains armed; NO FV copy/SEC/XNU. */\n'+anchor)
 prep.write_text(t)
 return dict(enabled=True,source_units=[str(lib/'CarrierLoadWitness.c')],
   witness_ranges=spans,witness_bytes=sum(z-a for a,z in spans),
   source_memory_writes=False,source_ram_release=False,stops_before_FV_copy=True,
   extends_watchdog=False,phone_eligible=False,flash_eligible=False,
   scope='real linked Shim read-only pattern diagnostic after guarded FDT/source validation; not source ownership, DMA retirement, UEFI or XNU')
