"""Classify complete USB lines without modifying or replaying the serial stream."""
import re

PANIC = re.compile(r'\bpanic(?:\(|:| cpu)|\bkernel panic\b', re.I)
TOUCH = re.compile(r'\bTPD:[GQ] ev=\d+ c=(\d{1,10}) \((\d{1,4}),(\d{1,4})\) '
                   r'tid=(\d{1,2}) st=(\d)\b')


class SerialEvents:
    def __init__(self):
        self.pending = b''
        self.offset = 0
        self.indices = set()
        self.expected_child = None
        self.panicked = False
        self.coords = None
        self.bus_counts = None

    def feed(self, data):
        parts = (self.pending + data).split(b'\n')
        self.pending = parts.pop()
        for raw in parts:
            offset = self.offset
            self.offset += len(raw) + 1
            line = raw.rstrip(b'\r').decode('ascii', 'replace')
            kind = self.classify(line)
            if kind == 'PANIC':
                self.panicked = True
            if kind:
                yield f'USB_RX+{offset} {kind}: {line}'
            if line.startswith(('[T]', '[PBAM00]', '[STAT]', '[HID]')):
                for sample in self.touch_events(line):
                    yield f'USB_RX+{offset} {sample}: {line}'
        # A reset can interrupt panic output before a newline arrives.
        if not self.panicked and self.pending:
            tail = self.pending.decode('ascii', 'replace')
            if PANIC.search(tail):
                self.panicked = True
                yield f'USB_RX+{self.offset} PANIC_PARTIAL: {tail}'
        if len(self.pending) > 8192:
            self.offset += len(self.pending) - 8192
            self.pending = self.pending[-8192:]

    def touch_events(self, line):
        # ev counts all SEC packets. c counts coordinates, not active fingers.
        match = TOUCH.search(line)
        if not match:
            if line.startswith('[T]'):
                yield 'I2C_UNPARSED'
            return
        count, x, y, tid, state = map(int, match.groups())
        previous, self.coords = self.coords, count
        if previous is None:
            if count:
                yield 'I2C_BASELINE'
            return
        if count == previous:
            if line.startswith('[T]'):
                yield 'I2C_NO_NEW_COORD'
            return
        if count < previous:
            yield 'I2C_COUNTER_RESET'
            return
        if count > previous + 1:
            yield 'I2C_SAMPLE_GAP'
        if not 1 <= tid <= 10 or state not in (1, 2, 3) or x > 719 or y > 1519:
            yield 'I2C_INVALID_CONTACT'
            return
        yield ('I2C_DOWN', 'I2C_MOVE', 'I2C_UP')[state - 1]

    def classify(self, line):
        if PANIC.search(line):
            return 'PANIC'
        for prefix, kind in (('[SMEM]', 'GPU_SMEM'),
                             ('[SMD]', 'GPU_SMD'),
                             ('[GPU-PWR]', 'GPU_POWER')):
            if line.startswith(prefix):
                return kind
        if line.startswith('[TPBUS]'):
            return self.bus_sample(line)
        if line.startswith('[EV]'):
            self.indices.clear()
            self.expected_child = 0
            return 'HID_FRAME'
        child = re.match(r'\[CH(\d+)\].*?\bidx=(\d+)', line)
        if child:
            ordinal, index = map(int, child.groups())
            # A lost EV header must not merge two independent CH0 samples.
            if ordinal != self.expected_child:
                self.indices.clear()
                self.expected_child = None
                return 'HID_FRAME_GAP'
            self.expected_child += 1
            if index in self.indices:
                return 'DUPLICATE_CONTACT_INDEX'
            self.indices.add(index)
            return 'HID_CONTACT'
        if line == '[TOUCH] trace ON':
            return 'TRACE_ON'
        if line == '[TUNE] set 0x36':
            return 'EVENT_LOG_NATIVE_EDGE'
        if line == '[TUNE] set 0x37':
            return 'EVENT_LOG_ON'
        if 'TPD:F' in line:
            return 'TOUCH_INIT_ERROR'
        if 'HID:' in line or line.startswith('[VBL]'):
            error = re.search(r'\berr=(?:0x)?([0-9a-fA-F]+)\b', line)
            if error and int(error[1], 16):
                return 'VBL_ERROR' if line.startswith('[VBL]') else 'HID_ERROR'
        if line.startswith(('[PBAM00]', '[STAT]')) and 'HID:rdy=1 drv=1' in line:
            if re.search(r'\berr=(?:0x)?0+\b', line):
                return 'HID_READY'
        if line.startswith(('[SWIPE]', '[TAP]')):
            return 'INJECTION'
        if line.startswith(('[FB]', '[VBL]')):
            return 'DISPLAY_COUNTERS'
        if line.startswith('[IPC]'):
            return 'IPC_COUNTERS'

    def bus_sample(self, line):
        fields = dict(re.findall(r'\b(\w+)=(-?\d{1,10})\b', line))
        try:
            clear, sense = int(fields['clear']), int(fields['sense'])
            counts = tuple(int(fields[k]) for k in ('polls', 'irq_low', 'fail', 'empty'))
        except KeyError:
            return 'TPBUS_UNPARSED'
        previous, self.bus_counts = self.bus_counts, counts
        if clear or sense:
            return 'TPBUS_INIT_ERROR'
        if previous is None or any(a < b for a, b in zip(counts, previous)):
            return 'TPBUS_BASELINE'
        polls, low, failures, empty = (a - b for a, b in zip(counts, previous))
        if failures:
            return 'TPBUS_READ_ERROR'
        if not polls:
            return 'TPBUS_NO_POLL'
        if not low:
            return 'TPBUS_NO_LOW_SAMPLE'
        # A FIFO drain can finish with an empty packet after valid events.
        return 'TPBUS_EMPTY_SEEN' if empty else 'TPBUS_ACTIVITY'


class TouchCapture:
    """Only for audited counter-only fb builds (v370 onward)."""

    def __init__(self, *, native_edge=False):
        self.native_edge = native_edge
        self.trace = self.tuned = self.ready = self.sent_tune = False
        self.next_sample = None
        self.last_sample = None
        self.stopped = False

    def observe(self, kind, now):
        if kind in ('PANIC', 'PANIC_PARTIAL'):
            self.stopped = True
        elif kind == 'TRACE_ON':
            self.trace = True
        elif kind == ('EVENT_LOG_NATIVE_EDGE' if self.native_edge else 'EVENT_LOG_ON'):
            self.tuned = True
        elif kind == 'HID_READY':
            self.ready = True
        elif kind in ('I2C_DOWN', 'I2C_MOVE', 'I2C_UP', 'INJECTION', 'HID_CONTACT', 'HID_FRAME_GAP'):
            self.next_sample = now + 0.5

    def poll(self, now):
        if self.stopped or not self.trace:
            return None
        if not self.sent_tune:
            self.sent_tune = True
            return 'tune 36' if self.native_edge else 'tune 37'
        if not self.tuned or not self.ready:
            return None
        if self.last_sample is None or (self.next_sample is not None and
                                        now >= self.next_sample and now - self.last_sample >= 2):
            self.last_sample = now
            self.next_sample = None
            return 'fb'
        return None


class GpuCapture:
    """One-shot metadata queue; never supply, upload, reset or execute GPU work."""

    COMMANDS = (('gpu smem', 'GPU_SMEM'),
                ('gpu smd', 'GPU_SMD'),
                ('gpu', 'GPU_POWER'))
    RESPONSE_TIMEOUT = 8.0
    WINDOW = 45.0
    SETTLE = 1.0

    def __init__(self):
        self.started = None
        self.sent_at = None
        self.last_response = None
        self.index = 0
        self.attempted = []
        self.status = 'waiting_native_edge'
        self.finished = False

    def cancel(self, reason='manual_command'):
        if not self.finished:
            self.status = reason
            self.finished = True

    def _expired(self, now):
        if self.finished or self.started is None:
            return self.finished
        if now - self.started >= self.WINDOW:
            self.cancel('window_timeout')
        elif (self.sent_at is not None and self.last_response is None and
              now - self.sent_at >= self.RESPONSE_TIMEOUT):
            self.cancel('response_timeout')
        return self.finished

    def observe(self, kind, now):
        if kind in ('PANIC', 'PANIC_PARTIAL'):
            self.cancel('panic')
        if self._expired(now):
            return
        if kind == 'EVENT_LOG_NATIVE_EDGE' and self.started is None:
            self.started = now
            self.status = 'active'
        elif (self.sent_at is not None and
              kind == self.COMMANDS[self.index][1]):
            # Only a matching complete line after an attempt counts. Metadata
            # output is not proof of device ownership or GPU execution.
            self.last_response = now

    def poll(self, now):
        if self._expired(now) or self.started is None:
            return None
        if self.sent_at is not None:
            if self.last_response is None or now - self.last_response < self.SETTLE:
                return None
            self.index += 1
            self.sent_at = self.last_response = None
            if self.index == len(self.COMMANDS):
                self.cancel('completed')
                return None
        command = self.COMMANDS[self.index][0]
        self.attempted.append(command)
        self.sent_at = now
        return command

    def summary(self):
        return {'attempted': list(self.attempted), 'status': self.status,
                'finished': self.finished, 'gpu_execution_verified': False}
