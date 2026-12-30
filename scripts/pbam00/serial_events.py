"""Classify complete USB lines without modifying or replaying the serial stream."""
import re

PANIC = re.compile(r'\bpanic(?:\(|:| cpu)|\bkernel panic\b', re.I)


class SerialEvents:
    def __init__(self):
        self.pending = b''
        self.offset = 0
        self.indices = set()
        self.panicked = False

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
        # A reset can interrupt panic output before a newline arrives.
        if not self.panicked and self.pending:
            tail = self.pending.decode('ascii', 'replace')
            if PANIC.search(tail):
                self.panicked = True
                yield f'USB_RX+{self.offset} PANIC_PARTIAL: {tail}'
        if len(self.pending) > 8192:
            self.offset += len(self.pending) - 8192
            self.pending = self.pending[-8192:]

    def classify(self, line):
        if PANIC.search(line):
            return 'PANIC'
        if line.startswith('[EV]'):
            self.indices.clear()
            return 'HID_FRAME'
        child = re.match(r'\[CH\d+\].*?\bidx=(\d+)', line)
        if child:
            index = int(child[1])
            if index in self.indices:
                return 'DUPLICATE_CONTACT_INDEX'
            self.indices.add(index)
            return 'HID_CONTACT'
        if line == '[TOUCH] trace ON':
            return 'TRACE_ON'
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
        if line.startswith('[T]'):
            return 'I2C_SAMPLE'
        if line.startswith(('[FB]', '[VBL]')):
            return 'DISPLAY_COUNTERS'
        if line.startswith('[IPC]'):
            return 'IPC_COUNTERS'


class TouchCapture:
    """v370 only: 'fb' is counter-only on this audited kernel, unlike v369."""

    def __init__(self):
        self.trace = self.tuned = self.ready = self.sent_tune = False
        self.next_sample = None
        self.last_sample = None
        self.stopped = False

    def observe(self, kind, now):
        if kind in ('PANIC', 'PANIC_PARTIAL'):
            self.stopped = True
        elif kind == 'TRACE_ON':
            self.trace = True
        elif kind == 'EVENT_LOG_ON':
            self.tuned = True
        elif kind == 'HID_READY':
            self.ready = True
        elif kind in ('I2C_SAMPLE', 'INJECTION', 'HID_CONTACT'):
            self.next_sample = now + 0.5

    def poll(self, now):
        if self.stopped or not self.trace:
            return None
        if not self.sent_tune:
            self.sent_tune = True
            return 'tune 37'
        if not self.tuned or not self.ready:
            return None
        if self.last_sample is None or (self.next_sample is not None and
                                        now >= self.next_sample and now - self.last_sample >= 2):
            self.last_sample = now
            self.next_sample = None
            return 'fb'
        return None
