"""Classify complete USB lines without modifying or replaying the serial stream."""
import re


class SerialEvents:
    def __init__(self):
        self.pending = b''
        self.offset = 0
        self.indices = set()

    def feed(self, data):
        parts = (self.pending + data).split(b'\n')
        self.pending = parts.pop()
        for raw in parts:
            offset = self.offset
            self.offset += len(raw) + 1
            line = raw.rstrip(b'\r').decode('ascii', 'replace')
            kind = self.classify(line)
            if kind:
                yield f'USB_RX+{offset} {kind}: {line}'
        if len(self.pending) > 8192:
            self.offset += len(self.pending) - 8192
            self.pending = self.pending[-8192:]

    def classify(self, line):
        if re.search(r'\bpanic(?:\(|:| cpu)|\bkernel panic\b', line, re.I):
            return 'PANIC'
        if line.startswith('[EV]'):
            self.indices.clear()
        child = re.match(r'\[CH\d+\].*?\bidx=(\d+)', line)
        if child:
            index = int(child[1])
            if index in self.indices:
                return 'DUPLICATE_CONTACT_INDEX'
            self.indices.add(index)
        if 'TPD:F' in line:
            return 'TOUCH_INIT_ERROR'
        if 'HID:' in line or line.startswith('[VBL]'):
            error = re.search(r'\berr=(?:0x)?([0-9a-fA-F]+)\b', line)
            if error and int(error[1], 16):
                return 'VBL_ERROR' if line.startswith('[VBL]') else 'HID_ERROR'
        if line.startswith(('[SWIPE]', '[TAP]')):
            return 'INJECTION'
        if line.startswith('[T]'):
            return 'I2C_SAMPLE'
        if line.startswith(('[FB]', '[VBL]')):
            return 'DISPLAY_COUNTERS'
