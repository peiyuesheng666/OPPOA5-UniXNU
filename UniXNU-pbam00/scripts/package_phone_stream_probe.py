"""Package the isolated DEBUG 64MiB phone-stream-probe using stock Android boot v0 layout.

Does NOT modify package_carrier_phone_loader.py or phone_context_profile.py.
Keeps original header (except kernel size and boot_id), ramdisk, appended DTB,
and AVB container policy unchanged. Stops after PbamStreamKernelSegments, before EBS/XNU.
"""
from pathlib import Path
import argparse
import datetime
import hashlib
import json
import shutil
import struct
import subprocess
import sys
import traceback
from a35_image import STOCK_SHA, unpack, boot_id, branch_target, shim_layout
from a35_developer_avb import attach, verify_container

ROOT = Path(__file__).resolve().parents[2]
HOLD = 'ed5cf0ccf1cd018afdc4e8cd7efeb83c7e69c9b8e93e90a0dee2f642dabafddb'


def sha(p):
    h = hashlib.sha256()
    buf = bytearray(65536)
    with Path(p).open('rb') as f:
        while True:
            n = f.readinto(buf)
            if not n:
                break
            h.update(memoryview(buf)[:n])
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--chain', type=Path, required=True)
    ap.add_argument('--data', type=Path, required=True)
    ap.add_argument('--allow-xnu', action='store_true')
    a = ap.parse_args()
    chain = a.chain.resolve()
    data = a.data.resolve()
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S%fZ')
    d = ROOT / 'out/test-logs' / ('phone-stream-probe-candidate-' + stamp)
    d.mkdir()
    m = dict(
        passed=False,
        profile='pbam00-phone-stream-probe-64m-v1',
        status='FAIL',
        device_access=False,
        camera_access=False,
        partition_readback=False,
        pixel_readback=False,
        source_ram_release=False,
        uefi_arena_64m=True,
        stream_kernel_experiment=True,
        phone_stream_probe=True,
        stops_before_ebs_and_xnu=True,
        bark_seconds_nominal=28,
        bite_seconds_nominal=31,
        XNU_executed=False,
    )
    try:
        cm = json.loads((chain / 'manifest.json').read_text())
        dm = json.loads((data / 'manifest.json').read_text())
        assert cm['passed'] and dm['passed'] and dm['chain'] == str(chain.relative_to(ROOT))
        assert cm.get('phone_stream_probe') is True
        assert cm.get('uefi_arena_64m') is True
        assert cm.get('stream_kernel_experiment') is True
        assert cm.get('model_reclaim_compiled') is False
        assert cm.get('qemu_carrier_handoff') is False
        assert cm.get('qemu_carrier_head_release') is False
        assert cm.get('qemu_carrier_ram_test') is False
        ps = cm['phone_stream_stage']
        if a.allow_xnu:
            assert ps.get('enter_xnu') is True
            assert ps['stops_before_ebs_and_xnu'] is False
            m['stops_before_ebs_and_xnu'] = False
            m['profile'] = 'pbam00-phone-stream-xnu-64m-v1'
        else:
            assert ps['bounded_after_segment_copy'] is True
            assert ps['stops_before_ebs_and_xnu'] is True
        assert ps['whole_image_stays_reserved'] is True
        assert ps['source_ram_release'] is False
        assert ps['guard_modified'] is False
        assert sha(chain / 'bound-shim.bin') == cm['shim_sha256'] == dm['shim_sha256']
        assert sha(chain / 'bound.fd') == cm['fd_sha256'] == dm['fd_sha256']
        assert sha(data / 'expanded-carrier.Image') == dm['source_image_sha256']
        assert sha(data / 'kernel-component.data') == dm['gzip_component_sha256']
        assert sha(ROOT / 'out/test-logs/PSTORE_LAYOUT_HOLD.json') == HOLD

        stockraw = (ROOT / 'out/stock/original-boot.img').read_bytes()
        assert hashlib.sha256(stockraw).hexdigest() == STOCK_SHA
        stock = unpack(stockraw)
        kernel = (data / 'kernel-component.data').read_bytes()
        header = bytearray(stock.header)
        struct.pack_into('<I', header, 8, len(kernel))
        header[576:608] = boot_id(kernel, stock.ramdisk)
        body = bytes(header) + kernel + bytes(-len(kernel) % stock.page) + stock.ramdisk + bytes(-len(stock.ramdisk) % stock.page)
        avbtool = Path('/root/sheng-pixelos/android/external/avb/avbtool.py')
        trial, avb = attach(stockraw, body, avbtool)
        parsed = unpack(trial)
        assert len(trial) == 67108864 and hashlib.sha256(parsed.image).hexdigest() == dm['source_image_sha256']
        assert parsed.ramdisk == stock.ramdisk and parsed.tail == stock.tail and parsed.page == 2048
        for i, (x, y) in enumerate(zip(stock.header, parsed.header)):
            if x != y:
                assert 8 <= i < 12 or 576 <= i < 608
        assert branch_target(parsed.image, 4, allow_link=False) == 0x1780000
        assert branch_target(parsed.image, 0x1780000, allow_link=False) == 0x1d33000
        entry, foot = shim_layout((chain / 'bound-shim.bin').read_bytes())
        assert branch_target(parsed.image, 0x1d33000, allow_link=False) == 0x1d33000 + entry
        assert foot == cm['actual_shim_bytes']
        assert avb['policy']['algorithm_type'] == 0 and avb['policy']['flags'] == 0 and not avb['authenticated']
        assert verify_container(stockraw, trial, avbtool)['policy'] == avb['policy']

        image = d / 'sec-uefi-boot.img'
        image.write_bytes(trial)
        m.update(
            passed=True,
            status='PASS',
            trace_id=cm['run_nonce'],
            nonce=cm['run_nonce'],
            pstore_slot=0,
            boot_bytes=len(trial),
            boot_sha256=sha(image),
            candidate_path=str(image.relative_to(ROOT)),
            expanded_image_bytes=len(parsed.image),
            chain=str(chain.relative_to(ROOT)),
            data=str(data.relative_to(ROOT)),
            hold_sha256=HOLD,
            source_header_changed_byte_ranges=[[8, 12], [576, 608]],
            ramdisk_sha256=hashlib.sha256(parsed.ramdisk).hexdigest(),
            appended_dtb_sha256=hashlib.sha256(parsed.tail).hexdigest(),
            metadata_policy_unchanged=True,
            avb=avb,
        )
    except Exception:
        m.update(passed=False, status='FAIL', error=traceback.format_exc())
    shutil.copy2(__file__, d / 'packager.py')
    (d / 'manifest.json').write_text(json.dumps(m, indent=2) + '\n')
    subprocess.run(
        [
            sys.executable,
            ROOT / 'UniXNU-pbam00/scripts/report.py',
            '[WSL离线/非真机] PBAM00 64MiB streaming 原厂v0候选打包 — ' + m['status'] + '；证据 ' + str(d.relative_to(ROOT)) + '；不证明UEFI/XNU运行。',
        ],
        check=True,
    )
    print(json.dumps({k: v for k, v in m.items() if k != 'avb'}, indent=2))
    print('EVIDENCE', d.relative_to(ROOT))
    return 0 if m['passed'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
