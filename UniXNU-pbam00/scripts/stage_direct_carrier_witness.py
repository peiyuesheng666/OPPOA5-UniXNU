"""Separate native direct v2 scanner; original templates/guard are unchanged."""
from pathlib import Path
from stage_compact_carrier_witness import stage as compact_stage
from stage_guard_epoch_profile import ROOT,PKG

def stage(workspace):
 m=compact_stage(workspace);ws=Path(workspace);p=ws/'BootShim/CarrierLoadWitnessNative.h';t=p.read_text()
 a=t.index('typedef struct { Phys base; } PbamNativeWitnessContext;')
 z=t.index('static int PbamLoadWitnessClock',a)
 assert t[a:z].count('static int PbamLoadWitnessPhysicalRead')==1
 t=t[:a]+'#include "CarrierLoadWitnessDirect.h"\n'+t[z:]
 before=""" PbamNativeWitnessContext ctx={source->plan.image.base};PbamWitnessResult result;
 int ok=PbamCheckCarrierLoadWitness(expected.nonce,epoch.Deadline,
  PbamLoadWitnessPhysicalRead,PbamLoadWitnessClock,&ctx,&result);"""
 after=""" PbamWitnessResult result;
 int ok=PbamCheckDirectCarrierLoadWitness(expected.nonce,epoch.Deadline,
  source->plan.image.base,PbamLoadWitnessClock,0,&result);"""
 assert t.count(before)==1
 p.write_text(t.replace(before,after))
 lib=ws/PKG/'Library/MemoryMapLib';src=ROOT/'uefi-pbam00'/PKG/'Library/MemoryMapLib'
 for n in ['CarrierLoadWitnessDirect.h','CarrierLoadWitnessDirect.c']:(lib/n).write_bytes((src/n).read_bytes())
 assert m['source_units']==[str(lib/'CarrierLoadWitness.c')]
 m['source_units']=[str(lib/'CarrierLoadWitnessDirect.c')]
 m.update(direct_reader=True,full_table_and_base_validated_before_source=True,
  word_reads_volatile=True,scan_scope_unchanged=True,clock_cadence_unchanged=True,
  output_private_until_return=True,guard_changed=False)
 return m
