"""Local, opt-in DEBUG kernel streaming experiment. Never changes pinned refs.

Stage only in a private disk workspace. No RAM grants, source release, changed
window reserve, XNU ABI changes, phone promotion or device commands.
"""
from pathlib import Path
import argparse
import difflib
import hashlib
import json
import shutil

ROOT = Path(__file__).resolve().parents[2]
PIN = 'd8953a808e25aca67890debe06d6f92ba88b5b7ae46b803341cd92f6f9151fb3'
INF_PIN = '3ae1feded485d67fc1c03b0da2ffb732cfbddbe0ad67944e5b352d5c922e411d'
HELPER = ROOT / 'uefi-pbam00/Platforms/OPPO/pbam00Pkg/Tests/CarrierStreamKernel.h'


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError('Pinned anchor absent or ambiguous: ' + old[:100])
    return text.replace(old, new, 1)


def bounded_parser(original):
    start = original.index('STATIC\nEFI_STATUS\nParseKernelHeader (')
    end = original.index('// Fileset segment offsets', start)
    parser = original[start:end]
    parser = replace_once(parser,
        'ParseKernelHeader (CONST UINT8 *Data, UINTN Size, UINTN Header, KERNEL *Kernel)',
        'PbamParseStreamHeader (CONST UINT8 *Data, UINTN Size, UINT64 FileBytes, UINTN Header, KERNEL *Kernel)')
    parser = replace_once(parser, '(Segment->FileOffset > Size)', '(Segment->FileOffset > FileBytes)')
    parser = replace_once(parser, '(Segment->FileSize > Size - Segment->FileOffset)',
                          '(Segment->FileSize > FileBytes - Segment->FileOffset)')
    return '// Bounded metadata parser derived from the pinned upstream parser.\n' + parser


def transform(original):
    marker = 'STATIC\nBOOLEAN\nAdtNode ('
    changed = replace_once(original, marker,
        bounded_parser(original) + '#include "CarrierStreamKernel.h"\n\n' + marker)
    changed = replace_once(changed, 'STATIC\nEFI_STATUS\nParseKernel (',
                           'STATIC\nEFI_STATUS\n__attribute__((used))\nParseKernel (')
    changed = replace_once(changed, '  EFI_FILE_PROTOCOL               *Root;',
        '  EFI_FILE_PROTOCOL               *Root;\n  EFI_FILE_PROTOCOL               *StreamKernel;')
    changed = replace_once(changed, '  Image = NULL;\n  Tree = NULL;',
        '  Image = NULL;\n  StreamKernel = NULL;\n  Tree = NULL;')
    changed = replace_once(changed,
        '  Status = ReadFile (Root, Request->KernelPath, KERNEL_LIMIT, &Image, &ImageSize);\n'
        '  if (EFI_ERROR (Status)) { goto Fail; }\n'
        '  Status = ParseKernel (Image, ImageSize, &Kernel);',
        '  Status = PbamOpenStreamKernel (Root, Request->KernelPath, &StreamKernel, &ImageSize, &Kernel);')
    changed = replace_once(changed,
        '  for (Index = 0; Index < Kernel.Count; Index++) {\n'
        '    CopyMem ((VOID *)(UINTN)(Address + Kernel.Segments[Index].Address - Kernel.Base),\n'
        '             (UINT8 *)Image + Kernel.Segments[Index].FileOffset, (UINTN)Kernel.Segments[Index].FileSize);\n'
        '  }',
        '  Status = PbamStreamKernelSegments (StreamKernel, ImageSize, &Kernel, Address, (UINTN)Used);\n'
        '  if (EFI_ERROR (Status)) { goto Fail; }')
    changed = replace_once(changed, '  FreePool (Image); Image = NULL;',
        '  Status = StreamKernel->Close (StreamKernel);\n'
        '  StreamKernel = NULL;\n'
        '  if (EFI_ERROR (Status)) { goto Fail; }')
    changed = replace_once(changed, 'Fail:\n  if (Root != NULL)',
        'Fail:\n  if (StreamKernel != NULL) { StreamKernel->Close (StreamKernel); }\n  if (Root != NULL)')
    # Standalone -O2 GCC conservatively warns about upstream out-parameters.
    # Keep warnings enabled; initialize them explicitly only in this overlay.
    changed = replace_once(changed, '  UINT64                   Start;\n  UINT64                   End;',
        '  UINT64                   Start = 0;\n  UINT64                   End = 0;')
    return changed


def stage(workspace):
    ws = Path(workspace).resolve()
    build_root = Path('/root/pbam00-build').resolve()
    if ws == build_root or not ws.is_relative_to(build_root):
        raise ValueError('A private /root/pbam00-build child is required')
    from disk_temp import disk_directory
    disk_directory(ws)
    driver = ws / 'DarwinBootPkg/Driver'
    source = driver / 'DarwinBoot.c'
    inf = driver / 'DarwinBoot.inf'
    original = source.read_text()
    original_inf = inf.read_text()
    if hashlib.sha256(source.read_bytes()).hexdigest() != PIN:
        raise ValueError('Expected untouched pinned loader C')
    if hashlib.sha256(inf.read_bytes()).hexdigest() != INF_PIN:
        raise ValueError('Expected untouched pinned loader INF')
    changed = transform(original)
    changed_inf = replace_once(original_inf, '  DarwinBoot.c', '  DarwinBoot.c\n  CarrierStreamKernel.h')
    changed_inf += ('\n[BuildOptions]\n'
                    '  GCC:DEBUG_*_AARCH64_CC_FLAGS = -DPBAM_STREAM_KERNEL_EXPERIMENT\n')
    patch = ''.join(difflib.unified_diff(original.splitlines(True), changed.splitlines(True),
                                        fromfile='a/DarwinBootPkg/Driver/DarwinBoot.c',
                                        tofile='b/DarwinBootPkg/Driver/DarwinBoot.c'))
    patch += ''.join(difflib.unified_diff(original_inf.splitlines(True), changed_inf.splitlines(True),
                                        fromfile='a/DarwinBootPkg/Driver/DarwinBoot.inf',
                                        tofile='b/DarwinBootPkg/Driver/DarwinBoot.inf'))
    source.write_text(changed)
    inf.write_text(changed_inf)
    shutil.copy2(HELPER, driver / HELPER.name)
    patch_path = ws / 'stream-kernel-experiment.patch'
    patch_path.write_text(patch)
    manifest = dict(experiment='PBAM_STREAM_KERNEL_EXPERIMENT', debug_only=True,
        local_patch=True, source_pin=PIN, inf_pin=INF_PIN,
        supported_filetype='standalone Mach-O MH_EXECUTE only; filesets refused',
        metadata_limit=131072, read_chunk_limit=65536,
        file_copied_to_pool=False, allocation_policy_changed=False,
        upstream_reserve_changed=False, new_ram_grants=False,
        source_ram_released=False, device_access=False, phone_eligible=False,
        runtime_verified=False, xnu_executed=False,
        source_sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
        helper_sha256=hashlib.sha256(HELPER.read_bytes()).hexdigest(),
        patch=str(patch_path))
    (ws/'stream-kernel-stage.json').write_text(json.dumps(manifest,indent=2)+'\n')
    return manifest


if __name__ == '__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--workspace',type=Path,required=True)
    args=ap.parse_args()
    print(json.dumps(stage(args.workspace),indent=2))
