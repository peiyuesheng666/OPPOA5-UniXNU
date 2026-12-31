"""Pure Win32 COM port R/W monitor for PBAM00 XNU USB CDC-ACM (VID_0525&PID_A4A7).
Zero external pip packages required; uses ctypes + winreg + CreateFileW/ReadFile/WriteFile.
Does NOT purge early boot logs on open, and polls <log>.cmd for interactive commands.
"""
import ctypes
from ctypes import wintypes
import json
from pathlib import Path
import re
import subprocess
import sys
import time
import winreg
from serial_events import GpuCapture, SerialEvents, TouchCapture

NO_WIN = getattr(subprocess, "CREATE_NO_WINDOW", 0)
GENERIC_READ = 0x80000000
GENERIC_WRITE = 0x40000000
OPEN_EXISTING = 3
INVALID_HANDLE_VALUE = wintypes.HANDLE(-1).value


class DCB(ctypes.Structure):
    _fields_ = [
        ("DCBlength", wintypes.DWORD),
        ("BaudRate", wintypes.DWORD),
        ("fBits", wintypes.DWORD),
        ("wReserved", wintypes.WORD),
        ("XonLim", wintypes.WORD),
        ("XoffLim", wintypes.WORD),
        ("ByteSize", wintypes.BYTE),
        ("Parity", wintypes.BYTE),
        ("StopBits", wintypes.BYTE),
        ("XonChar", ctypes.c_char),
        ("XoffChar", ctypes.c_char),
        ("ErrorChar", ctypes.c_char),
        ("EofChar", ctypes.c_char),
        ("EvtChar", ctypes.c_char),
        ("wReserved1", wintypes.WORD),
    ]


class COMMTIMEOUTS(ctypes.Structure):
    _fields_ = [
        ("ReadIntervalTimeout", wintypes.DWORD),
        ("ReadTotalTimeoutMultiplier", wintypes.DWORD),
        ("ReadTotalTimeoutConstant", wintypes.DWORD),
        ("WriteTotalTimeoutMultiplier", wintypes.DWORD),
        ("WriteTotalTimeoutConstant", wintypes.DWORD),
    ]


k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.CreateFileW.restype = wintypes.HANDLE
k32.CreateFileW.argtypes = [
    wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
    ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE,
]
k32.SetCommState.argtypes = [wintypes.HANDLE, ctypes.POINTER(DCB)]
k32.GetCommState.argtypes = [wintypes.HANDLE, ctypes.POINTER(DCB)]
k32.SetCommTimeouts.argtypes = [wintypes.HANDLE, ctypes.POINTER(COMMTIMEOUTS)]
k32.ReadFile.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
k32.WriteFile.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
k32.CloseHandle.argtypes = [wintypes.HANDLE]
k32.EscapeCommFunction.argtypes = [wintypes.HANDLE, wintypes.DWORD]


def list_com_ports() -> dict[str, str]:
    ports = {}
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"HARDWARE\DEVICEMAP\SERIALCOMM") as key:
            i = 0
            while True:
                try:
                    name, val, _ = winreg.EnumValue(key, i)
                    ports[str(val)] = str(name)
                    i += 1
                except OSError:
                    break
    except OSError:
        pass
    return ports


PBAM_INSTANCE = r"USB\VID_0525&PID_A4A7\b658f72c"
locate_node = ctypes.WinDLL("cfgmgr32").CM_Locate_DevNodeW
locate_node.argtypes = [ctypes.POINTER(wintypes.DWORD), wintypes.LPWSTR, wintypes.ULONG]
locate_node.restype = wintypes.ULONG


def find_pbam_com_port(baseline_ports: set[str]) -> str | None:
    # The registry persists after unplug. Require a live PnP instance as well.
    node = wintypes.DWORD()
    if locate_node(ctypes.byref(node), PBAM_INSTANCE, 0) != 0:
        return None
    path = 'SYSTEM\\CurrentControlSet\\Enum\\' + PBAM_INSTANCE + r'\Device Parameters'
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, path) as key:
            port, kind = winreg.QueryValueEx(key, 'PortName')
    except OSError:
        return None
    if kind != winreg.REG_SZ or not re.fullmatch(r'COM[1-9]\d*', port):
        return None
    # The same exact, live USB serial may reuse a registry COM number.
    # baseline_ports contains stale registry entries too; identity is above.
    if 'usbser' not in list_com_ports().get(port, '').lower():
        return None
    return port


def capture_serial(port: str, log_path: Path, stop_flag: list[bool], send_cmd: str | None = None, duration: float = 480.0, *, v370_trace=False, passive=False) -> dict:
    info = {"port": port, "bytes": 0, "opened": False, "error": None}
    if not port or find_pbam_com_port(set()) != port:
        info['error'] = 'not the live PBAM00 serial interface'
        return info
    cmd_file = log_path.with_suffix(".cmd")
    path = f"\\\\.\\{port}"
    access = GENERIC_READ if passive else GENERIC_READ | GENERIC_WRITE
    h = k32.CreateFileW(path, access, 0, None, OPEN_EXISTING, 0, None)
    if h == INVALID_HANDLE_VALUE:
        info["error"] = f"CreateFileW failed err={ctypes.get_last_error()}"
        return info
    try:
        if find_pbam_com_port(set()) != port:
            info['error'] = 'PBAM00 port changed during open'
            return info
        dcb = DCB()
        dcb.DCBlength = ctypes.sizeof(DCB)
        if k32.GetCommState(h, ctypes.byref(dcb)):
            dcb.BaudRate = 115200
            dcb.ByteSize = 8
            dcb.Parity = 0
            dcb.StopBits = 0
            dcb.fBits = 0x00000001 | 0x00000010  # fBinary | fDtrControl=ENABLE
            k32.SetCommState(h, ctypes.byref(dcb))
        to = COMMTIMEOUTS(20, 0, 80, 0, 200)
        if not k32.SetCommTimeouts(h, ctypes.byref(to)):
            info['error'] = f'SetCommTimeouts failed err={ctypes.get_last_error()}'
            return info
        k32.EscapeCommFunction(h, 5)  # SETDTR
        k32.EscapeCommFunction(h, 3)  # SETRTS
        # NOTE: intentionally NO PurgeComm so early boot printf buffer is preserved!
        info["opened"] = True

        buf = ctypes.create_string_buffer(4096)
        read_n = wintypes.DWORD(0)
        read_once = False
        sent_status = False
        t0 = time.monotonic()
        events = SerialEvents()
        native_edge = log_path.name in ('v372-usb-serial.log', 'v373-usb-serial.log', 'v374-usb-serial.log', 'v375-usb-serial.log', 'v377-usb-serial.log', 'v378-usb-serial.log', 'v379-usb-serial.log', 'v380-usb-serial.log', 'v381-usb-serial.log')
        capture = TouchCapture(native_edge=native_edge) if v370_trace else None
        gpu = (GpuCapture() if v370_trace and not passive and
               log_path.name == 'v381-usb-serial.log' else None)
        manual_control = False
        with log_path.open("ab") as lf, log_path.with_suffix('.events').open('a', encoding='utf-8') as ef:
            events.offset = lf.tell()
            print(f'USB_RX+{events.offset} OPEN: {port} passive={passive}', file=ef, flush=True)

            def send(command, source):
                offset = lf.tell()
                payload = (command + '\r\n').encode('ascii')
                written = wintypes.DWORD(0)
                ok = k32.WriteFile(h, payload, len(payload), ctypes.byref(written), None)
                if not ok or written.value != len(payload):
                    info['tx_error'] = f'{source} {command}: {written.value}/{len(payload)} bytes'
                    print(f'USB_RX+{offset} TX_ERROR:', info['tx_error'], file=ef, flush=True)
                    return False
                print(f'USB_RX+{offset} {source}: {command}', file=ef, flush=True)
                return True

            while not stop_flag[0] and (time.monotonic() - t0) < duration:
                auto = None
                if gpu and cmd_file.exists():
                    gpu.cancel()
                    capture.stopped = True
                    manual_control = True
                can_send = (read_once and not passive and not events.panicked and
                            not events.pending and 'tx_error' not in info)
                if not can_send or cmd_file.exists():
                    pass
                elif not manual_control and not sent_status and (time.monotonic() - t0) > 1.2:
                    sent_status = True
                    auto = send_cmd or 's'
                elif capture and sent_status and not manual_control:
                    now = time.monotonic()
                    if gpu and not gpu.finished:
                        # Let touch setup request tune36, but never interleave
                        # automatic fb with the metadata request/response queue.
                        auto = (gpu.poll(now) if capture.sent_tune else
                                capture.poll(now))
                    else:
                        auto = capture.poll(now)
                if auto:
                    if not send(auto, 'AUTO') and gpu:
                        gpu.cancel('tx_error')
                        capture.stopped = True
                # Poll interactive command drop-file
                elif can_send and cmd_file.exists():
                    try:
                        raw_cmd = cmd_file.read_text("utf-8", errors="replace")
                        if raw_cmd.strip():
                            cmd_file.unlink(missing_ok=True)
                            for ln in raw_cmd.splitlines():
                                ln = ln.strip()
                                if ln and not ln.isascii():
                                    print('TX_REJECTED: non-ASCII command', file=ef, flush=True)
                                    break
                                if ln and not send(ln, 'CMD'):
                                    break
                    except OSError:
                        pass
                ok = k32.ReadFile(h, buf, len(buf), ctypes.byref(read_n), None)
                read_once = True
                if not ok:
                    if gpu:
                        gpu.cancel('disconnected')
                    err = ctypes.get_last_error()
                    info["error"] = f"ReadFile ended err={err}"
                    print(f'USB_RX+{lf.tell()} DISCONNECT: {info["error"]}', file=ef, flush=True)
                    break
                if read_n.value > 0:
                    chunk = buf.raw[: read_n.value]
                    lf.write(chunk)
                    lf.flush()
                    info["bytes"] += len(chunk)
                    for event in events.feed(chunk):
                        print(event, file=ef, flush=True)
                        kind = event.split(':', 1)[0].split()[1]
                        if events.panicked:
                            info['panic'] = True
                        now = time.monotonic()
                        if capture:
                            capture.observe(kind, now)
                        if gpu:
                            gpu.observe(kind, now)
                        if kind not in ('I2C_MOVE', 'I2C_NO_NEW_COORD', 'HID_FRAME', 'HID_CONTACT', 'HID_READY'):
                            print(event, flush=True)
                else:
                    time.sleep(0.03)
            if gpu:
                if not gpu.finished:
                    gpu.cancel('monitor_stopped')
                info['gpu_capture'] = gpu.summary()
    finally:
        k32.CloseHandle(h)
    return info


def watch_boot(baseline, log_path, stop, result, *, trace, duration=700.0, passive=False):
    """Watch one attended boot; never replay commands across a USB disconnect."""
    deadline = time.monotonic() + duration
    sessions = result['sessions'] = []
    while not stop[0] and time.monotonic() < deadline:
        port = find_pbam_com_port(baseline)
        if port and not stop[0]:
            result['found_port'] = port
            print(f'USB_SERIAL_PORT_FOUND={port} passive={passive}', flush=True)
            cap = capture_serial(port, log_path, stop, send_cmd='t' if trace else 's',
                                 duration=deadline - time.monotonic(),
                                 v370_trace=trace and not passive, passive=passive)
            sessions.append(cap)
            result['bytes'] += cap['bytes']
            passive |= cap['opened']
            result['opened'] = passive
            if cap.get('panic'):
                result['panic'] = True
            if cap['error']:
                print(f"USB_SERIAL_ERROR={cap['error']}", flush=True)
            else:
                break
        time.sleep(0.4)


def main():
    out_log = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("out/live/v364-usb-serial.log")
    timeout_s = float(sys.argv[2]) if len(sys.argv) > 2 else 120.0
    out_log.parent.mkdir(parents=True, exist_ok=True)
    baseline = set(list_com_ports().keys())
    print(f"BASELINE_COM_PORTS={sorted(baseline)}", flush=True)
    deadline = time.monotonic() + timeout_s
    port = None
    while time.monotonic() < deadline:
        port = find_pbam_com_port(set())  # standalone attach may find an already live target
        if port:
            break
        time.sleep(0.5)
    if not port:
        print("NO_PBAM_COM_PORT_FOUND", flush=True)
        return 1
    print(f"FOUND_PORT={port}", flush=True)
    stop = [False]
    res = capture_serial(port, out_log, stop, send_cmd="s", duration=max(10.0, deadline - time.monotonic()))
    print(json.dumps(res, ensure_ascii=False), flush=True)
    return 0 if res.get("opened") else 2


if __name__ == "__main__":
    raise SystemExit(main())
