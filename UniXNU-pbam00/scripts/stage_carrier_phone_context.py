"""Journal the real fresh-context path, without RAM release or guard changes."""
from pathlib import Path
from stage_guard_epoch_profile import PKG
from stage_carrier_cpu_roots import sha

def stage(workspace):
    ws = Path(workspace).resolve()
    if ws == Path('/root/pbam00-build') or not ws.is_relative_to(Path('/root/pbam00-build')):
        raise ValueError('private disk build workspace required')
    sec = ws / PKG / 'Sec'
    c = sec / 'CarrierFreshContextSec.c'
    inf = sec / 'BoundImageSec.inf'
    text = c.read_text()
    cfg = inf.read_text()
    assert 'PBAM_CARRIER_CPU_ROOTS' in cfg
    assert 'PhoneLoaderEvent' not in text
    header = '../Tests/CarrierPhoneLoaderDxe/PhoneLoaderJournal.h'
    assert (sec / header).is_file()
    text = text.replace('#include <PiPei.h>', '#include <PiPei.h>\n#include "' + header + '"')
    mark = ' if(EFI_ERROR(roots))PbamCarrierFreshContextRefuse(roots);'
    assert text.count(mark) == 1
    text = text.replace(mark, mark + '\n PhoneLoaderEvent(31,EFI_SUCCESS,0);')
    mark = ' PbamFreshCarrierContext context;'
    assert text.count(mark) == 1
    # Emitted only after full reconstruction and ready/deadline checks succeed.
    mark = ' LoadDxeCoreFromFv(NULL,0);'
    assert text.count(mark) == 1
    text = text.replace(mark, ' PhoneLoaderEvent(32,EFI_SUCCESS,sizeof context);\n' + mark)
    mark = ' __asm__ volatile(""::"r"(Status):"memory");for(;;)'
    assert text.count(mark) == 1
    text = text.replace(mark, ' PhoneLoaderEvent(33,Status,0);\n' + mark)
    cfg = cfg.replace('-DPBAM_CARRIER_CPU_ROOTS',
                      '-DPBAM_CARRIER_CPU_ROOTS -DPBAM_PHONE_LOADER_DIAGNOSTIC')
    c.write_text(text)
    inf.write_text(cfg)
    return dict(version=1, events=[31, 32, 33], source_ram_release=False,
                guard_modified=False, phone_execution_verified=False,
                context_sha256=sha(c), inf_sha256=sha(inf),
                scope='Five primary roots and fresh SEC stack/context only; not AP/DMA closure or RAM ownership')
