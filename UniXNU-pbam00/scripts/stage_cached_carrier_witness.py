"""Opt-in private stack page cache for v2 witness only; not a source RAM grant."""
from pathlib import Path
from stage_compact_carrier_witness import stage as compact_stage
from stage_guard_epoch_profile import ROOT

def stage(workspace):
 m=compact_stage(workspace);ws=Path(workspace);p=ws/'BootShim/CarrierLoadWitnessNative.h';t=p.read_text()
 a=t.index('typedef struct { Phys base; } PbamNativeWitnessContext;')
 z=t.index('static int PbamLoadWitnessClock',a)
 old=t[a:z]
 assert old.count('static int PbamLoadWitnessPhysicalRead')==1 and old.count('const volatile unsigned')==1
 t=t[:a]+'#include "CarrierLoadWitnessCachedRead.h"\n'+t[z:]
 before='PbamNativeWitnessContext ctx={source->plan.image.base};'
 assert t.count(before)==1
 t=t.replace(before,'PbamNativeWitnessContext ctx={.base=source->plan.image.base,.cached_page=~0u};')
 p.write_text(t);src=ROOT/'uefi-pbam00/BootShim/CarrierLoadWitnessCachedRead.h'
 (ws/'BootShim'/src.name).write_bytes(src.read_bytes())
 m.update(cached_reader=True,cache_scope='private stack, full page validated on miss',
  word_reads_volatile=True,scan_scope_unchanged=True,clock_cadence_unchanged=True,guard_changed=False)
 return m
