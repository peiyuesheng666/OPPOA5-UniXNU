#!/usr/bin/env python3
"""Explicit attended PBAM00 COM upload, one exclusive handle, no retry/replay.

Does not flash, reboot, stage DMA, read back files or touch GPU/SMMU registers.
Only ordinary pm4/pfp pinned inputs can be installed through the v377 protocol.
"""
import argparse
import ctypes
from ctypes import wintypes
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import sys
import subprocess

try:
    from .gpu_firmware_upload import UploadError, UploadSession, load_firmware
except ImportError:
    from gpu_firmware_upload import UploadError, UploadSession, load_firmware

ROOT = Path(__file__).resolve().parents[2]


class WindowsSerial:
    def __init__(self, monitor):
        self.monitor, self.handle = monitor, None
        self.closed_confirmed = True
        self.port = monitor.find_pbam_com_port(set())
        if not self.port:
            raise UploadError('No live b658f72c PBAM00 COM instance')
        self.handle = monitor.k32.CreateFileW('\\\\.\\' + self.port,
            monitor.GENERIC_READ | monitor.GENERIC_WRITE, 0, None, monitor.OPEN_EXISTING, 0, None)
        if self.handle == monitor.INVALID_HANDLE_VALUE:
            self.handle = None
            raise UploadError('Exclusive PBAM00 COM open failed; leave any existing owner running')
        self.closed_confirmed = False
        try:
            if not self.check_identity():
                raise UploadError('PBAM00 instance changed during exclusive open')
            dcb = monitor.DCB()
            dcb.DCBlength = ctypes.sizeof(dcb)
            if not monitor.k32.GetCommState(self.handle, ctypes.byref(dcb)):
                raise UploadError('GetCommState failed')
            dcb.BaudRate, dcb.ByteSize, dcb.Parity, dcb.StopBits = 115200, 8, 0, 0
            dcb.fBits = 0x11  # fBinary and DTR enabled, no flow-control blocking.
            if not monitor.k32.SetCommState(self.handle, ctypes.byref(dcb)):
                raise UploadError('SetCommState failed')
            timeouts = monitor.COMMTIMEOUTS(20, 0, 80, 0, 200)
            if not monitor.k32.SetCommTimeouts(self.handle, ctypes.byref(timeouts)):
                raise UploadError('SetCommTimeouts failed')
            for code in (5, 3):  # SETDTR, SETRTS; do not purge early RX.
                if not monitor.k32.EscapeCommFunction(self.handle, code):
                    raise UploadError('COM control setup failed')
        except BaseException:
            self.close()
            raise

    def check_identity(self):
        return self.monitor.find_pbam_com_port(set()) == self.port

    def write(self, payload):
        count = wintypes.DWORD()
        if not self.monitor.k32.WriteFile(self.handle, payload, len(payload), ctypes.byref(count), None):
            raise UploadError('WriteFile failed; command state uncertain, no retry')
        return count.value

    def read(self):
        buffer = ctypes.create_string_buffer(4096)
        count = wintypes.DWORD()
        if not self.monitor.k32.ReadFile(self.handle, buffer, len(buffer), ctypes.byref(count), None):
            raise UploadError('ReadFile failed/disconnected; no reconnect')
        if count.value > len(buffer):
            raise UploadError('Invalid ReadFile count')
        return buffer.raw[:count.value]

    def close(self):
        if self.handle is not None:
            handle, self.handle = self.handle, None
            if not self.monitor.k32.CloseHandle(handle):
                raise UploadError('CloseHandle failed')
            self.closed_confirmed = True


def evidence_directory(path):
    path = path.absolute()
    parent = ROOT / 'out/test-logs'
    if path.resolve() != path or not path.is_relative_to(parent) or path == parent:
        raise UploadError('Evidence must be a new directory under project out/test-logs')
    path.mkdir(parents=True, exist_ok=False)
    return path


def run(files, evidence, monitor, *, session_timeout=240.0, cancelled=None):
    summary = {'serial': 'b658f72c', 'environment': 'attended XNU COM firmware install',
               'status': 'FAILED', 'readback': False, 'gpu_execution': False,
               'reboots': False, 'partition_flash': False, 'committed': [], 'com_closed': False}
    transport = session = None
    try:
        with (evidence / 'rx.raw.log').open('xb') as raw, (evidence / 'events.jsonl').open('x', encoding='utf-8') as events:
            def event(record):
                events.write(json.dumps(record) + '\n')
                events.flush()
            transport = WindowsSerial(monitor)
            summary['port'] = transport.port
            session = UploadSession(transport, raw, event, session_timeout=session_timeout,
                                    cancelled=cancelled)
            summary.update(session.upload(files))
            transport.close()
    except (UploadError, OSError, KeyboardInterrupt) as error:
        summary.update(status='FAILED', error=str(error) or type(error).__name__)
    finally:
        if session:
            summary.update(committed=list(session.committed), commands=session.commands, rx_bytes=session.rx_bytes)
        if transport:
            try:
                transport.close()
            except UploadError as error:
                summary.update(status='FAILED', close_error=str(error))
        summary['com_closed'] = transport is not None and getattr(transport, 'closed_confirmed', False) is True
        (evidence / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n', encoding='utf-8')
    return summary


def wsl_project_path():
    return '/mnt/' + ROOT.drive[0].lower() + ROOT.as_posix()[2:]


def record_result(evidence, summary):
    """Register every native attempt, including failure, through Ubuntu WSL."""
    project = wsl_project_path()
    message = ('[真机 b658f72c / Windows USB I/O] 普通GPU微码COM安装 — '
               + summary['status'] + '；已确认commit=' + ','.join(summary['committed'])
               + '；' + summary.get('error', '') + '；证据 '
               + evidence.relative_to(ROOT).as_posix()
               + '；不回读、不重启、不刷写分区；不是GPU执行证据。')
    message = ' '.join(message.splitlines())
    command = ['wsl.exe', '-d', 'Ubuntu-22.04', '--', 'env',
               'TMPDIR=/root/pbam00-build/.tmp', 'python3',
               project + '/UniXNU-pbam00/scripts/report.py', message]
    (evidence / 'report.command.json').write_text(json.dumps(command, ensure_ascii=False), encoding='utf-8')
    rc, stdout, stderr = 'ERROR', b'', b''
    try:
        process = subprocess.run(command, capture_output=True, timeout=30,
                                 creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        rc, stdout, stderr = process.returncode, process.stdout, process.stderr
    except subprocess.TimeoutExpired as error:
        rc, stdout, stderr = 'TIMEOUT', error.stdout or b'', error.stderr or b''
    except OSError as error:
        stderr = str(error).encode('utf-8')
    (evidence / 'report.stdout').write_bytes(stdout)
    (evidence / 'report.stderr').write_bytes(stderr)
    (evidence / 'report.rc').write_text(str(rc), encoding='utf-8')
    summary['report_recorded'] = rc == 0
    summary['report_rc'] = rc
    (evidence / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n', encoding='utf-8')
    return rc == 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--attended', action='store_true', required=True,
                        help='Operator is currently attending the authorized target')
    parser.add_argument('--firmware-dir', type=Path, default=ROOT / 'out/adreno-firmware')
    parser.add_argument('--evidence', type=Path, default=ROOT / 'out/test-logs' /
                        ('gpu-com-upload-' + datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%S%fZ')))
    args = parser.parse_args()
    if os.name != 'nt':
        parser.error('Native Windows USB I/O only; develop and test under Ubuntu-22.04 WSL')
    try:
        files = load_firmware(args.firmware_dir)  # Both pins checked before native COM import/open.
        evidence = evidence_directory(args.evidence)
        try:
            from . import usb_serial_monitor_win as monitor
        except ImportError:
            import usb_serial_monitor_win as monitor
        summary = run(files, evidence, monitor)
        record_result(evidence, summary)
    except (UploadError, OSError) as error:
        parser.exit(1, str(error) + '\n')
    print(json.dumps(summary), flush=True)
    return 0 if summary['status'] == 'WRITE_CLOSE_ACKNOWLEDGED' and summary['report_recorded'] else 1


if __name__ == '__main__':
    sys.exit(main())
