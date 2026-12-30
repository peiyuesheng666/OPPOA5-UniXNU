import unittest

from scripts.pbam00.serial_events import SerialEvents, TouchCapture


class CaptureTests(unittest.TestCase):
    def setUp(self):
        self.events = SerialEvents()
        self.capture = TouchCapture()

    def feed(self, line, now):
        kinds = []
        for b in (line + '\r\n').encode():
            for event in self.events.feed(bytes([b])):
                kind = event.split(':', 1)[0].split()[1]
                kinds.append(kind)
                self.capture.observe(kind, now)
        return kinds

    def test_confirmation_and_samples(self):
        poll = self.capture.poll
        self.assertIsNone(poll(1))
        self.feed('[TOUCH] trace ON', 2)
        self.assertEqual(poll(2), 'tune 37')
        self.assertIsNone(poll(3))
        self.feed('[TUNE] set 0x37', 4)
        self.assertIsNone(poll(5))
        self.feed('[PBAM00] TPD:G ev=0 c=0 (0,0) tid=0 st=0 HID:rdy=1 drv=1 err=0', 6)
        self.assertEqual(poll(6), 'fb')
        self.assertEqual(self.feed('[T] TPD:G ev=1 c=1 (1,10) tid=1 st=1', 6.5), ['I2C_DOWN'])
        self.assertIsNone(poll(7.1))
        self.feed('[CH0] idx=1 tch=0', 7.9)
        self.assertIsNone(poll(8))
        self.assertEqual(poll(8.5), 'fb')
        self.assertIsNone(poll(12))
        self.assertEqual(self.feed('[SWIPE] rpt:0->21', 14), ['INJECTION'])
        self.assertEqual(poll(15), 'fb')
        self.feed('panic(cpu 0)', 16)
        self.feed('[TAP] rpt:21->26', 17)
        self.assertIsNone(poll(18))

    def test_native_edge_control_requires_matching_ack(self):
        self.capture = TouchCapture(native_edge=True)
        self.feed('[TOUCH] trace ON', 1)
        self.assertEqual(self.capture.poll(2), 'tune 36')
        self.feed('[PBAM00] HID:rdy=1 drv=1 err=0', 3)
        self.feed('[TUNE] set 0x37', 4)
        self.assertIsNone(self.capture.poll(5))
        self.feed('[TUNE] set 0x36', 6)
        self.assertEqual(self.capture.poll(7), 'fb')

    def test_error_and_frame_boundaries(self):
        self.assertEqual(self.feed('[PBAM00] TPD:F HID:rdy=1 drv=1 err=0', 1), ['TOUCH_INIT_ERROR'])
        self.assertEqual(self.feed('[STAT] HID:rdy=1 drv=1 err=2af', 2), ['HID_ERROR'])
        self.assertEqual(self.feed('[VBL] sent=0 err=0x02', 3), ['VBL_ERROR'])
        self.assertFalse(self.capture.ready)
        for i in range(2):
            self.assertEqual(self.feed('[EV] nch=2', i), ['HID_FRAME'])
            self.assertEqual(self.feed('[CH0] idx=0 tch=1', i), ['HID_CONTACT'])
            self.assertEqual(self.feed('[CH1] idx=0 tch=0', i), ['DUPLICATE_CONTACT_INDEX'])

    def test_missing_frame_header_is_not_a_duplicate_contact(self):
        self.feed('[EV] nch=1', 1)
        self.feed('[CH0] idx=1', 2)
        self.feed('[T] EV] opt=0xb0G ev=65', 3)
        self.assertEqual(self.feed('[CH0] idx=1', 4), ['HID_FRAME_GAP'])
        self.assertEqual(self.feed('[CH1] idx=1', 5), ['HID_FRAME_GAP'])
        self.feed('[EV] nch=1', 6)
        self.assertEqual(self.feed('[CH0] idx=1', 7), ['HID_CONTACT'])

    def test_bus_samples_are_not_coordinates(self):
        def bus(polls, low=0, fail=0, empty=0, sense=0):
            return self.feed(f'[TPBUS] id=ac7a70 boot=80 clear=0 sense={sense} polls={polls} '
                             f'irq_low={low} gpio65=1 empty={empty} fail={fail} last_error=-2', polls)

        self.assertEqual(bus(0, sense=-3), ['TPBUS_INIT_ERROR'])
        self.assertEqual(bus(10), ['TPBUS_NO_LOW_SAMPLE'])
        self.assertEqual(bus(10), ['TPBUS_NO_POLL'])
        self.assertEqual(bus(20, 1, 1), ['TPBUS_READ_ERROR'])
        self.assertEqual(bus(30, 2, 1, 1), ['TPBUS_EMPTY_SEEN'])
        self.assertEqual(bus(40, 3, 1, 1), ['TPBUS_ACTIVITY'])
        self.assertEqual(bus(1), ['TPBUS_BASELINE'])
        self.assertEqual(self.feed('[TPBUS] polls=20', 2), ['TPBUS_UNPARSED'])
        self.assertIsNone(self.capture.next_sample)
        self.assertIsNone(self.events.coords)

    def test_panic_without_terminator(self):
        self.feed('[TOUCH] trace ON', 1)
        self.assertEqual(list(self.events.feed(b'boot\r\npan')), [])
        offset = self.events.offset
        self.assertEqual(list(self.events.feed(b'ic(cpu 0')),
                         [f'USB_RX+{offset} PANIC_PARTIAL: panic(cpu 0'])
        self.assertTrue(self.events.panicked)
        self.capture.observe('PANIC_PARTIAL', 2)
        self.assertIsNone(self.capture.poll(3))
        self.assertEqual(list(self.events.feed(b')')), [])
        self.assertEqual(list(self.events.feed(b'\n')), [f'USB_RX+{offset} PANIC: panic(cpu 0)'])

    def test_coordinate_counter_is_not_packet_or_contact_count(self):
        def sample(ev, count, state, tid=1, x=719, y=1519, suffix=''):
            return self.feed(f'[T] up=77ms TPD:G ev={ev} c={count} ({x},{y}) '
                             f'tid={tid} st={state} {suffix}', ev)

        self.assertEqual(sample(6, 2, 1), ['I2C_BASELINE'])
        self.assertEqual(sample(7, 2, 1), ['I2C_NO_NEW_COORD'])
        self.assertIsNone(self.capture.next_sample)
        self.assertEqual(sample(8, 3, 1), ['I2C_DOWN'])
        self.assertEqual(sample(9, 4, 2), ['I2C_MOVE'])
        self.assertEqual(sample(12, 7, 3), ['I2C_SAMPLE_GAP', 'I2C_UP'])
        self.assertEqual(sample(13, 8, 1, tid=0), ['I2C_INVALID_CONTACT'])
        self.assertEqual(sample(14, 9, 0), ['I2C_INVALID_CONTACT'])
        self.assertEqual(sample(15, 10, 2, y=1520), ['I2C_INVALID_CONTACT'])
        self.assertEqual(sample(16, 11, 3, suffix='HID:rdy=1 drv=1 err=2af'),
                         ['HID_ERROR', 'I2C_UP'])
        self.assertEqual(sample(1, 0, 0), ['I2C_COUNTER_RESET'])
        self.assertEqual(self.feed('[T] TPD:G ev=2', 2), ['I2C_UNPARSED'])
