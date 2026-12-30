"""Bounded ordinary-microcode upload; no device discovery or automatic retries.

Transport provides check_identity(), write(bytes)->count and read()->bytes.
All RX is preserved verbatim; TX events contain offsets, never firmware hex.
"""
import hashlib
import re
import stat
import time
from pathlib import Path

try:
    from .serial_events import PANIC
    from .stage_adreno_firmware import INPUTS
except ImportError:
    from serial_events import PANIC
    from stage_adreno_firmware import INPUTS

FIRMWARE = {'pm4': ('a530_pm4.fw', 19572), 'pfp': ('a530_pfp.fw', 16144)}
ACK = re.compile(rb'\[GPU-FW\] op=(status|begin|data|commit|abort|usage) '
                 rb'errno=([0-9]{1,5}) active=([01]) received=([0-9]{1,6}) '
                 rb'expected=([0-9]{1,6}) readback=0 execution=unverified')


class UploadError(RuntimeError):
    pass


def validate_firmware(files):
    """Validate both before opening a port or writing any firmware commands."""
    if set(files) != set(FIRMWARE):
        raise UploadError('Both ordinary firmware inputs are required')
    for kind, (name, size) in FIRMWARE.items():
        data = files[kind]
        if not isinstance(data, bytes) or len(data) != size or hashlib.sha256(data).hexdigest() != INPUTS[name]:
            raise UploadError(f'Unrecognized local {kind} input')


def load_firmware(folder):
    folder = Path(folder).absolute()
    if folder.resolve() != folder or not folder.is_dir():
        raise UploadError('Local input folder must exist without symbolic links')
    files = {}
    for kind, (name, size) in FIRMWARE.items():
        path = folder / name
        if path.resolve() != path or not stat.S_ISREG(path.stat().st_mode) or path.stat().st_size != size:
            raise UploadError(f'Unexpected local {kind} input type or length')
        with path.open('rb') as stream:
            files[kind] = stream.read(size + 1)
    validate_firmware(files)
    return files


class UploadSession:
    def __init__(self, transport, raw_rx, event, *, command_timeout=3.0,
                 session_timeout=240.0, clock=time.monotonic, cancelled=None):
        if not 0 < command_timeout <= 30 or not command_timeout <= session_timeout <= 480:
            raise ValueError('Invalid bounded upload timeouts')
        self.transport, self.raw_rx, self.event = transport, raw_rx, event
        self.command_timeout, self.clock = command_timeout, clock
        self.cancelled = cancelled
        self.deadline = clock() + session_timeout
        self.pending = b''
        self.rx_bytes = self.commands = 0
        self.committed = []

    def _identity(self):
        if self.cancelled is not None and self.cancelled():
            raise UploadError('Upload cancelled; state retained, no retry or abort')
        if self.clock() >= self.deadline:
            raise UploadError('Upload session deadline reached; no retry')
        if not self.transport.check_identity():
            raise UploadError('Live PBAM00 USB instance changed; no reconnect')

    def _read(self):
        chunk = self.transport.read()
        if not isinstance(chunk, bytes) or len(chunk) > 4096:
            raise UploadError('Invalid serial read result')
        self.raw_rx.write(chunk)
        self.raw_rx.flush()
        self.rx_bytes += len(chunk)
        self.pending += chunk
        if PANIC.search(self.pending.decode('ascii', 'replace')):
            raise UploadError('Kernel panic seen; no further commands')
        parts = self.pending.split(b'\n')
        self.pending = parts.pop()
        if len(self.pending) > 8192 or any(len(line) > 8192 for line in parts):
            raise UploadError('Oversized serial line; raw RX retained')
        acknowledgements = []
        for line in parts:
            line = line.rstrip(b'\r')
            match = ACK.fullmatch(line)
            if match:
                op, *numbers = match.groups()
                acknowledgements.append((op.decode('ascii'), *(int(n) for n in numbers)))
            elif b'[GPU-FW]' in line or line.startswith(b'[ERR]'):
                raise UploadError('Malformed or unsupported firmware-console response')
        return bool(chunk), acknowledgements

    def _drain(self):
        # Preserve early RX. A pending ACK/partial line cannot authenticate a new command.
        deadline = min(self.deadline, self.clock() + self.command_timeout)
        while self.clock() < deadline:
            self._identity()
            present, acks = self._read()
            if acks:
                raise UploadError('Stale firmware ACK before upload; no commands sent')
            if not present:
                if self.pending:
                    raise UploadError('Incomplete serial line before upload')
                return
        raise UploadError('Serial stream did not become idle before upload')

    def exchange(self, command, state, *, kind=None, offset=None):
        op = command.split()[2]
        payload = (command + '\r\n').encode('ascii')
        if len(payload) >= 128:
            raise UploadError('Command exceeds kernel line buffer')
        self._identity()
        self.event({'event': 'tx_attempt', 'op': op, 'kind': kind, 'offset': offset,
                    'bytes': len(payload), 'rx_offset': self.rx_bytes})
        self.commands += 1
        if self.transport.write(payload) != len(payload):
            raise UploadError(f'Short serial write for {op}; no retransmission')
        deadline = min(self.deadline, self.clock() + self.command_timeout)
        while self.clock() < deadline:
            self._identity()
            _, acks = self._read()
            if not acks:
                continue
            if len(acks) != 1:
                raise UploadError('Multiple firmware ACKs for one command')
            ack_op, errno, active, received, expected = acks[0]
            self.event({'event': 'ack', 'op': ack_op, 'errno': errno, 'active': active,
                        'received': received, 'expected': expected, 'rx_offset': self.rx_bytes})
            if ack_op != op or errno or (active, received, expected) != state:
                raise UploadError(f'Unexpected {op} ACK: op={ack_op} errno={errno} state={active}/{received}/{expected}')
            if self.pending:
                # Finish a concurrent diagnostic line before transmitting another command.
                while self.clock() < deadline and self.pending:
                    self._identity()
                    _, extra = self._read()
                    if extra:
                        raise UploadError('Unexpected extra firmware ACK')
                if self.pending:
                    raise UploadError('Incomplete diagnostic line after ACK')
            return
        raise UploadError(f'ACK timeout for {op}; state uncertain, no retry or abort')

    def upload(self, files):
        validate_firmware(files)
        self._drain()
        self.exchange('gpu fw status', (0, 0, 0))
        for kind in FIRMWARE:
            data = files[kind]
            self.exchange('gpu fw begin ' + kind, (1, 0, len(data)), kind=kind)
            for offset in range(0, len(data), 32):
                chunk = data[offset:offset + 32]
                self.exchange(f'gpu fw data {offset:x} {chunk.hex()}',
                              (1, offset + len(chunk), len(data)), kind=kind, offset=offset)
            self.exchange('gpu fw commit', (0, 0, 0), kind=kind)
            self.committed.append(kind)
        self.exchange('gpu fw status', (0, 0, 0))
        return {'status': 'WRITE_CLOSE_ACKNOWLEDGED', 'committed': list(self.committed),
                'commands': self.commands, 'rx_bytes': self.rx_bytes,
                'readback': False, 'gpu_execution': False,
                'persistence': 'not verified by readback or power-loss testing'}
