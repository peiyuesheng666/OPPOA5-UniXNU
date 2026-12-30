from pathlib import Path
import subprocess, os, sys, time, json, hashlib, re, traceback, threading

R = Path(r'C:\Users\Dev裴月笙\Documents\ChatGPT\OPPOA5iOS')
E = Path(__file__).parent
ADB = r'C:\Users\Dev裴月笙\AppData\Local\Android\Sdk\platform-tools\adb.exe'
SERIAL = 'b658f72c'
NO_WIN = getattr(subprocess, 'CREATE_NO_WINDOW', 0)

sys.path.insert(0, str(E))
import usb_serial_monitor_win as usbmon

image = (R / sys.argv[1]).resolve()
tag = sys.argv[2]
assert image.is_relative_to(R / 'out' / 'test-logs') and image.name == 'sec-uefi-boot.img'
assert tag == 'v369'

audit = json.loads((E / 'v369-final-candidate-audit.json').read_text(encoding='utf-8'))
assert audit['passed'] and hashlib.sha256(image.read_bytes()).hexdigest() == audit['boot_sha256']
assert audit['flags']['_pbam_compact_diag_enabled']['value'] == 1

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
    'runner': 'windows-python-req10-silent-usbmon-rw-v369',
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
    bid = a('shell', 'cat /proc/sys/kernel/random/boot_id').stdout.decode().strip()
    assert re.fullmatch(r'[0-9a-f-]{36}', bid), bid
    return bid

def snapshot(name):
    out = D / name
    out.mkdir()
    names = a('shell', 'ls -1 /sys/fs/pstore', check=False)
    hashes = {}
    if names and names.returncode == 0:
        for n in sorted(x.strip() for x in names.stdout.decode().splitlines() if x.strip()):
            assert re.fullmatch(r'dmesg-ramoops-\d+', n), n
            data = a('exec-out', f'cat /sys/fs/pstore/{n}', timeout=20).stdout
            (out / n).write_bytes(data)
            hashes[n] = hashlib.sha256(data).hexdigest()
    (out / 'hashes.json').write_text(json.dumps(hashes, indent=2), encoding='utf-8')
    return hashes

outcome = '未开始'
stop_usb = [False]
usb_result = {'found_port': None, 'bytes': 0}

def usb_watcher(baseline_ports, log_path):
    t_end = time.monotonic() + 700.0
    while not stop_usb[0] and time.monotonic() < t_end:
        port = usbmon.find_pbam_com_port(baseline_ports)
        if port:
            usb_result['found_port'] = port
            print(f'USB_SERIAL_PORT_FOUND={port}', flush=True)
            cap = usbmon.capture_serial(port, log_path, stop_usb, send_cmd='s', duration=max(5.0, t_end - time.monotonic()))
            usb_result.update(cap)
            break
        time.sleep(0.4)

try:
    a('shell', 'getprop ro.product.model; getprop ro.product.device; cat /sys/devices/soc0/soc_id')
    old = identity()
    summary['pre_boot_id'] = old
    before = snapshot('pstore-before')
    summary['pstore_before'] = before
    baseline_src = E / 'v367' / 'summary.json'
    if baseline_src.exists():
        baseline = json.loads(baseline_src.read_text(encoding='utf-8')).get('pstore_after', {})
        for k, h in baseline.items():
            if k != 'dmesg-ramoops-0' and k in before:
                assert before[k] == h, ('protected baseline mismatch', k)
    for n, h in before.items():
        p = D / 'pstore-before' / n
        assert hashlib.sha256(p.read_bytes()).hexdigest() == h, ('archive mismatch', n)
        with p.open('r+b') as saved:
            os.fsync(saved.fileno())
    with (D / 'pstore-before' / 'hashes.json').open('r+b') as saved:
        os.fsync(saved.fileno())
    assert hashlib.sha256(image.read_bytes()).hexdigest() == audit['boot_sha256']
    summary['offline_candidate_identity_audit'] = 'v369-final-candidate-audit.json'
    summary['protected_baseline_verified'] = True
    summary['baseline_source'] = 'v367/summary.json'
    summary['previous_candidate_hash_from_history'] = '7819c440f4b1a613443d57105bb302ab1905e6f2ffbed29d9235c150f22b3f51'
    assert identity() == old, 'boot changed during preflight'
    a('shell', 'rm -f /sys/fs/pstore/dmesg-ramoops-0', check=False)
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
    usb_log = R / 'out' / 'live' / f'{tag}-usb-serial.log'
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
    wt.join(timeout=3)
    summary['usb_serial'] = usb_result
    if not new:
        summary['recovery_timeout_720s'] = True
        outcome = f"刷写命令返回成功，720秒内未回到Recovery；USB串口={usb_result}；未自动重试或重启"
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
        outcome = f"刷写命令返回成功，{summary['return_seconds']}秒检测到新Recovery boot_id={new}，日志{rel_t}，USB串口={usb_result}；保护日志逐文件相同={all(summary['protected_logs_equal'].values())}；具体运行阶段待解析"
except BaseException as ex:
    stop_usb[0] = True
    summary['error'] = repr(ex)
    outcome = '中止/失败：' + repr(ex) + '；未自动重试或恢复原厂，请检查原始命令输出'
    traceback.print_exc()
finally:
    summary['outcome'] = outcome
    (D / 'summary.json').write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding='utf-8')
    print('OUTCOME=' + outcome, flush=True)
    rel_d = str(D.relative_to(R)).replace('\\', '/')
    msg = f'[真机 b658f72c] {tag} IOMFB 60Hz VBL(slot5/sel72/73/registerNotificationPort)+触控UI响应实测 — {outcome}；证据 {rel_d}；无分区回读、无相机、未访问其他设备。'
    subprocess.run(['wsl', '-d', 'Ubuntu-22.04', '--', 'python3', '/mnt/c/Users/Dev裴月笙/Documents/ChatGPT/OPPOA5iOS/UniXNU-pbam00/scripts/report.py', msg], check=False, creationflags=NO_WIN)

if 'error' in summary:
    raise SystemExit(1)
