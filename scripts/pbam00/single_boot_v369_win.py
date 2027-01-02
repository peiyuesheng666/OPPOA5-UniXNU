from pathlib import Path
import subprocess, os, sys, time, json, hashlib, re, traceback, threading

R = Path(r'C:\Users\Dev裴月笙\Documents\ChatGPT\OPPOA5iOS')
E = R / 'out/test-logs/v152-irq-witness-20261228T073428Z'
ADB = r'C:\Users\Dev裴月笙\AppData\Local\Android\Sdk\platform-tools\adb.exe'
SERIAL = 'b658f72c'
NO_WIN = getattr(subprocess, 'CREATE_NO_WINDOW', 0)

sys.path.insert(0, str(Path(__file__).resolve().parent))
import usb_serial_monitor_win as usbmon
from gpu_firmware_upload import load_firmware
from gpu_boot_session import watch_boot_with_upload
from phone_candidate import load_v380_audit, load_v381_audit, verify_previous_baseline

options = sys.argv[3:]
if not __debug__ or options not in (['--attended'], ['--attended', '--upload-gpu-firmware']):
    raise SystemExit('Requires an attended test and enabled safety assertions; optional --upload-gpu-firmware follows --attended')
install_gpu_firmware = '--upload-gpu-firmware' in options
if install_gpu_firmware and sys.argv[2] != 'v377':
    raise SystemExit('GPU firmware boot upload requires the audited v377 protocol')
firmware_files = load_firmware(R / 'out/adreno-firmware') if install_gpu_firmware else None
image = (R / sys.argv[1]).resolve()
tag = sys.argv[2]
assert image.is_relative_to(R / 'out' / 'test-logs') and image.name == 'sec-uefi-boot.img'
previous = {'v369': 'v368', 'v370': 'v369', 'v371': 'v370', 'v372': 'v371', 'v373': 'v372', 'v374': 'v373', 'v375': 'v373', 'v377': 'v373', 'v378': 'v373', 'v379': 'v378', 'v380': 'v379', 'v381': 'v380'}[tag]
usb_log = R / 'out' / 'live' / f'{tag}-usb-serial.log'
assert not any(p.exists() for p in (usb_log, usb_log.with_suffix('.cmd'), usb_log.with_suffix('.events')))

candidate_audit_path = f'{tag}-final-candidate-audit.json'
extended_candidate_audit_path = None
if tag == 'v381':
    audit, candidate_audit_path, extended_candidate_audit_path = load_v381_audit(R, image)
elif tag == 'v380':
    audit, candidate_audit_path, extended_candidate_audit_path = load_v380_audit(R, image)
else:
    audit = json.loads((E / candidate_audit_path).read_text(encoding='utf-8'))
assert audit['passed'] and hashlib.sha256(image.read_bytes()).hexdigest() == audit['boot_sha256']
assert audit['flags']['_pbam_compact_diag_enabled']['value'] == 1
traced = {
    'v381': ('74df58adc02cff06247f438b8fd6d38e802ca3f160913ef7214eeaeee598e80a',
             '8f86a21860977378467b3bb4600bfb80bbb8f840d6e18db003da1c264350df5b'),
    'v380': ('931e783d6fed6ac15c8eb05a19f49182c491ab8c1674b38de372b3f217b0c4a0',
             'a193da5d9a96c1ac7c851a81852100b2b485a057c2d4c1347096d19e3191a98c'),
    'v379': ('d207545ed1e4663f4d03ad77fe75f6e7da1c4bd0fa5b0bf64a1dfb0038bcf1da',
             'edf48c57b929a3aaec98ce363f483d5f5babdb777294135284d22e3fb1323b4e'),
    'v378': ('adbe9300a4d95e422c12e18aaa5067d7d555f6f640e1803fab8d9397682f466a',
             'f35be2a73419d7c99706b17c55cff083753fd059cfadf240064dc5fd89791a23'),
    'v370': ('0ba7d00a919d41be5f7cec0a9f4a6175350409fc5f8f6fc7a30cb273d7cd125c',
             '21ae44ed2c8ad3a889db3b05b228cdbf6e35c25032ee4125a30640c93220b4e2'),
    'v371': ('2127c2bbf518206f5ec01ae69265d63ee164a9176dbd4d74d607b31ae16decdc',
             'de83e52279f573e56bcbc0b495612245958968e7e99d7d3c2f4f98c495b3e376'),
    'v372': ('5a572fd4db9518c316c60768bf547fa859574abaa3a50f6741e9265c67b1f190',
             'bc391353ebf937e2d40464a90a691a7e60a028a1035b75f92b96544c10c16a9e'),
    'v373': ('2826225b40c362ba6877f6b2591e634f6c9d05febe6b52859e15169832d4a088',
             'bcf885c49514a8380a5da13261d6af8d33298e98ca7433de33589fcc26c88eee'),
    'v374': ('62c046c90c04751da32fcee17e5d17c55efc34920efbaf3916039a16943b545d',
             '69dc0c73fb29b3277cf178adce542cb64a2e3d93222fbe0494c2a6aec2d6c962'),
    'v375': ('96432fddd7ca63ddf79382bb4fd9d3b32783c04e9497d86f9331b9368f58011b',
             '5e86ff20e647085cf5ae31cc150648d191bbf554b60d595f8cd053e2f00cd58a'),
    'v377': ('492555807f6fd1fb635d326fb6cce9649d58aea9655897c7bd174386a49ab00c',
             'd76fd9fb82dcddaaadcd785c6a611700b2f2499b508727d7a424ebeb0d305ac5'),
}
if tag in traced:
    assert (audit['boot_sha256'], audit['kernel_sha256']) == traced[tag]
    assert audit['resident_spans_verified'] == 65
    assert all(audit['flags'][k]['value'] == 0 for k in ('_pbam_irq_diag_enabled', '_pbam_exec_diag_enabled'))

D = E / tag
D.mkdir(exist_ok=False)
env = os.environ.copy()
env['ADB_NO_START_SERVER'] = '1'
seq = 0
summary = {
    'tag': tag,
    'serial': SERIAL,
    'image': str(image.relative_to(R)).replace('\\', '/'),
    'image_sha256': hashlib.sha256(image.read_bytes()).hexdigest(),
    'phone_boot_proven': False,
    'runner': f'windows-python-req10-silent-usbmon-rw-{tag}',
}

def a(*args, stdin=None, timeout=15, check=True):
    global seq
    seq += 1
    pth = D / f'{seq:03d}'
    pth.with_suffix('.command.json').write_text(json.dumps([ADB, '-s', SERIAL, *args], ensure_ascii=False), encoding='utf-8')
    try:
        p = subprocess.run([ADB, '-s', SERIAL, *args], env=env, stdin=stdin, capture_output=True, timeout=timeout, creationflags=NO_WIN)
    except subprocess.TimeoutExpired as ex:
        pth.with_suffix('.stdout').write_bytes(ex.stdout or b'')
        pth.with_suffix('.stderr').write_bytes(ex.stderr or b'')
        pth.with_suffix('.timeout').write_text(str(timeout), encoding='utf-8')
        if check:
            raise
        return None
    pth.with_suffix('.stdout').write_bytes(p.stdout)
    pth.with_suffix('.stderr').write_bytes(p.stderr)
    pth.with_suffix('.rc').write_text(str(p.returncode), encoding='utf-8')
    if check and p.returncode != 0:
        raise RuntimeError(f'adb failed rc={p.returncode}: {args} stderr={p.stderr.decode(errors="replace")!r}')
    return p

def identity():
    st = a('get-state').stdout.decode().strip()
    assert st == 'recovery', f'expected recovery, got {st!r}'
    info = a('shell', 'getprop ro.product.model; getprop ro.product.device; cat /sys/devices/soc0/soc_id')
    assert info.stdout.split() == [b'PBAM00', b'PBAM00', b'338'], 'target identity mismatch'
    bid = a('shell', 'cat /proc/sys/kernel/random/boot_id').stdout.decode().strip()
    assert re.fullmatch(r'[0-9a-f-]{36}', bid), bid
    return bid

def snapshot(name):
    out = D / name
    out.mkdir()
    mounts = a('shell', 'cat /proc/mounts').stdout.splitlines()
    assert any(row.split()[1:3] == [b'/sys/fs/pstore', b'pstore'] for row in mounts)
    names = a('shell', 'ls -1 /sys/fs/pstore')
    hashes = {}
    if names and names.returncode == 0:
        for n in sorted(x.strip() for x in names.stdout.decode().splitlines() if x.strip()):
            assert re.fullmatch(r'dmesg-ramoops-\d+', n), n
            data = a('exec-out', f'cat /sys/fs/pstore/{n}', timeout=20).stdout
            assert data and not data.startswith(b'cat:'), n
            (out / n).write_bytes(data)
            hashes[n] = hashlib.sha256(data).hexdigest()
    (out / 'hashes.json').write_text(json.dumps(hashes, indent=2), encoding='utf-8')
    return hashes

outcome = '未开始'
stop_usb = [False]
usb_result = {'found_port': None, 'bytes': 0}

def usb_watcher(baseline_ports, log_path):
    try:
        if install_gpu_firmware:
            watch_boot_with_upload(baseline_ports, log_path, stop_usb, usb_result,
                files=firmware_files, evidence=D / 'gpu-firmware-install', monitor=usbmon)
        else:
            usbmon.watch_boot(baseline_ports, log_path, stop_usb, usb_result, trace=tag in traced)
    except Exception as ex:
        usb_result['error'] = repr(ex)
        traceback.print_exc()

try:
    old = identity()
    summary['pre_boot_id'] = old
    before = snapshot('pstore-before')
    summary['pstore_before'] = before
    baseline = json.loads((E / previous / 'summary.json').read_text(encoding='utf-8'))
    if previous in traced:
        assert baseline['image_sha256'] == traced[previous][0] and 'error' not in baseline
    summary['previous_baseline_gate'] = verify_previous_baseline(
        E / previous, baseline, old, before, SERIAL)
    # R6515: cold power loss cleared volatile records. Verify both surviving
    # archives; an absent live slot must never be reported as a live match.
    history = {}
    for v, phase in [('v357', 'after'), ('v358', 'before')]:
        record = json.loads((E / v / 'summary.json').read_text(encoding='utf-8'))
        assert record['serial'] == SERIAL
        for i in range(1, 7):
            key = f'dmesg-ramoops-{i}'
            raw = (E / v / f'pstore-{phase}' / key).read_bytes()
            digest = hashlib.sha256(raw).hexdigest()
            assert raw and digest == record[f'pstore_{phase}'][key]
            assert history.setdefault(key, digest) == digest
            if key in before:
                assert before[key] == digest
    summary['protected_archive_sha256'] = history
    summary['absent_before'] = sorted(history.keys() - before.keys())
    for n, h in before.items():
        p = D / 'pstore-before' / n
        assert hashlib.sha256(p.read_bytes()).hexdigest() == h, ('archive mismatch', n)
        with p.open('r+b') as saved:
            os.fsync(saved.fileno())
    with (D / 'pstore-before' / 'hashes.json').open('r+b') as saved:
        os.fsync(saved.fileno())
    assert hashlib.sha256(image.read_bytes()).hexdigest() == audit['boot_sha256']
    summary['offline_candidate_identity_audit'] = candidate_audit_path
    if extended_candidate_audit_path:
        summary['extended_candidate_audit'] = extended_candidate_audit_path
    summary['baseline_source'] = f'{previous}/summary.json'
    summary['previous_candidate_hash_from_history'] = baseline['image_sha256']
    assert usbmon.find_pbam_com_port(set()) is None, 'unexpected live XNU serial port'
    assert identity() == old, 'boot changed during preflight'
    if 'dmesg-ramoops-0' in before:
        a('shell', 'rm -f /sys/fs/pstore/dmesg-ramoops-0')
    print('PRE_BOOT_ID=' + old, flush=True)
    print('IMAGE_SHA256=' + summary['image_sha256'], flush=True)
    with image.open('rb') as src:
        p = a('exec-in', 'dd of=/dev/block/bootdevice/by-name/boot bs=4096 && sync', stdin=src, timeout=60)
    dd = (p.stdout + p.stderr).decode(errors='replace')
    print('DD_OUTPUT=' + dd, flush=True)
    summary['dd_output'] = dd
    amounts = [line.split()[0] for line in dd.splitlines() if ' bytes' in line and line.split() and line.split()[0].isdigit()]
    if amounts:
        assert int(amounts[-1]) == image.stat().st_size, ('dd byte count mismatch', dd, image.stat().st_size)
    else:
        summary['dd_byte_count_unavailable'] = True
    summary['write_returned_success'] = True

    baseline_ports = set(usbmon.list_com_ports().keys())
    wt = threading.Thread(target=usb_watcher, args=(baseline_ports, usb_log), daemon=True)
    wt.start()

    t0 = time.monotonic()
    a('reboot', check=False)
    summary['reboot_requested'] = True
    print('REBOOT_REQUESTED', flush=True)
    new = None
    while time.monotonic() - t0 < 720:
        p = a('get-state', timeout=4, check=False)
        if p and p.returncode == 0 and p.stdout.strip() == b'recovery':
            q = a('shell', 'cat /proc/sys/kernel/random/boot_id', timeout=5, check=False)
            if q and q.returncode == 0:
                candidate = q.stdout.decode().strip()
                if re.fullmatch(r'[0-9a-f-]{36}', candidate) and candidate != old:
                    new = candidate
                    break
        time.sleep(5)
    stop_usb[0] = True
    wt.join(timeout=35)
    assert not wt.is_alive(), 'USB owner did not stop; inspect live process, do not start another'
    summary['usb_serial'] = usb_result
    if not new:
        summary['recovery_timeout_720s'] = True
        outcome = f"刷写命令返回成功，720秒内未回到Recovery；USB RX={usb_result['bytes']}；未自动重试或重启"
    else:
        summary['return_seconds'] = round(time.monotonic() - t0, 2)
        summary['post_boot_id'] = new
        print('FRESH_RECOVERY=' + new + ' elapsed=' + str(summary['return_seconds']), flush=True)
        time.sleep(5)
        assert identity() == new
        after = snapshot('pstore-after')
        summary['pstore_after'] = after
        protected = {n: h for n, h in before.items() if n != 'dmesg-ramoops-0'}
        summary['protected_logs_equal'] = {n: after.get(n) == h for n, h in protected.items()}
        summary['absent_after'] = sorted(history.keys() - after.keys())
        assert summary['absent_after'] == summary['absent_before'], 'protected slot inventory changed'
        assert all(summary['protected_logs_equal'].values()), 'protected logs changed; inspect archive, no retry'
        if 'dmesg-ramoops-0' in after:
            raw = (D / 'pstore-after' / 'dmesg-ramoops-0').read_bytes()
            target = R / 'out' / 'live' / f'{tag}-slot0.log'
            assert not target.exists()
            target.write_bytes(raw)
            summary['new_slot0_differs'] = after.get('dmesg-ramoops-0') != before.get('dmesg-ramoops-0')
            rel_t = str(target.relative_to(R)).replace('\\', '/')
            print(raw.decode(errors='replace'), flush=True)
        else:
            rel_t = 'MISSING_SLOT0'
        a('shell', 'dmesg', timeout=15)
        outcome = f"刷写命令返回成功，{summary['return_seconds']}秒检测到新Recovery boot_id={new}，日志{rel_t}，USB RX={usb_result['bytes']}；主机历史保护槽核验6个，机上保护文件比对一致{len(protected)}个；具体运行阶段待解析"
except BaseException as ex:
    stop_usb[0] = True
    summary['error'] = repr(ex)
    outcome = '中止/失败：' + repr(ex) + '；未自动重试或恢复原厂，请检查原始命令输出'
    traceback.print_exc()
finally:
    stop_usb[0] = True
    if 'wt' in globals() and wt.is_alive():
        wt.join(timeout=35)
        if wt.is_alive():
            summary['error'] = summary.get('error', '') + '; USB worker still live: no new owner permitted'
    summary['usb_serial'] = usb_result
    if install_gpu_firmware:
        install = usb_result.get('gpu_firmware_install', {})
        summary['firmware_install_confirmed'] = (
            install.get('status') == 'WRITE_CLOSE_ACKNOWLEDGED' and
            install.get('com_closed') is True and install.get('report_recorded') is True)
        outcome += '；普通微码安装=' + install.get('status', 'NOT_ATTEMPTED') + '（不代表GPU执行）'
    summary['outcome'] = outcome
    (D / 'summary.json').write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding='utf-8')
    print('OUTCOME=' + outcome, flush=True)
    rel_d = str(D.relative_to(R)).replace('\\', '/')
    purpose = ('普通微码安装ACK+被动COM日志；GPU执行未验收' if install_gpu_firmware else
               '已验证SMEM资源输入+只读SMEM/SMD/GPU元数据采集（GPU执行未验收）' if tag == 'v381' else
               'IPC接收/copyout见证+SMEM创建失败阶段+真实触摸UI响应' if tag == 'v380' else
               'SEC固定联系人槽+最终内嵌SMEM资源+真实触摸UI响应' if tag == 'v379' else
               '共享SMEM/SMD只读发现+真实触摸UI响应' if tag == 'v378' else
               'SEC状态恢复/只读扫描状态+真实触摸UI响应' if tag in ('v375', 'v377') else
               'IOMFB 60Hz VBL(slot5/sel72/73/registerNotificationPort)+触控UI响应')
    msg = f'[真机 b658f72c] {tag} {purpose}实测 — {outcome}；证据 {rel_d}；无分区回读、无相机、未访问其他设备。'
    subprocess.run(['wsl', '-d', 'Ubuntu-22.04', '--', 'python3', '/mnt/c/Users/Dev裴月笙/Documents/ChatGPT/OPPOA5iOS/UniXNU-pbam00/scripts/report.py', msg], check=False, creationflags=NO_WIN)

if ('error' in summary or usb_result.get('error') or
        (install_gpu_firmware and not summary.get('firmware_install_confirmed'))):
    raise SystemExit(1)
