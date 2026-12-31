"""Synthetic complete-line GPU diagnosis, not physical SMEM/GPU execution."""
import unittest
from scripts.pbam00 import serial_events

class GpuCaptureTests(unittest.TestCase):
    def capture(self):
        return serial_events.GpuCapture()

    def test_response_classification_and_partial_lines_without_execution_claim(self):
        parser=serial_events.SerialEvents()
        self.assertEqual(list(parser.feed(b'[SMEM] mapping_rc=0xe00002be')),[])
        event=list(parser.feed(b' stage=header_ram_alias\r\n'))[0]
        self.assertIn('GPU_SMEM:',event)
        self.assertIn('mapping_rc=0xe00002be',event)
        self.assertIn('GPU_SMD:',list(parser.feed(b'[SMD] metadata=repeatable_observation ownership=unproven\n'))[0])
        self.assertIn('GPU_POWER:',list(parser.feed(b'[GPU-PWR] read_only=1 execution=unverified\n'))[0])

    def test_native_confirmation_three_metadata_commands_once_and_settle(self):
        c=self.capture()
        self.assertIsNone(c.poll(0))
        c.observe('TRACE_ON',1);c.observe('HID_READY',1)
        self.assertIsNone(c.poll(1))
        c.observe('EVENT_LOG_ON',1)
        self.assertIsNone(c.poll(2))
        c.observe('EVENT_LOG_NATIVE_EDGE',2)
        self.assertEqual(c.poll(2),'gpu smem')
        self.assertIsNone(c.poll(3))
        c.observe('GPU_POWER',3) # Wrong/stale response does not advance SMEM.
        self.assertIsNone(c.poll(3))
        c.observe('GPU_SMEM',3)
        self.assertIsNone(c.poll(3.5))
        c.observe('GPU_SMEM',3.8)
        self.assertIsNone(c.poll(4.5))
        self.assertEqual(c.poll(4.9),'gpu smd')
        c.observe('GPU_SMD',5)
        self.assertEqual(c.poll(6.1),'gpu')
        c.observe('GPU_POWER',6.2)
        self.assertIsNone(c.poll(7.3))
        self.assertTrue(c.finished)
        self.assertIsNone(c.poll(100))
        self.assertEqual(c.summary()['attempted'],['gpu smem','gpu smd','gpu'])
        self.assertNotIn('gpu stage',c.summary()['attempted'])

    def test_missing_response_stops_without_resending_or_advancing(self):
        c=self.capture();c.observe('EVENT_LOG_NATIVE_EDGE',0)
        self.assertEqual(c.poll(0),'gpu smem')
        self.assertIsNone(c.poll(7))
        self.assertIsNone(c.poll(9))
        self.assertTrue(c.finished)
        c.observe('GPU_SMEM',10)
        self.assertIsNone(c.poll(11))
        self.assertEqual(c.summary()['attempted'],['gpu smem'])
        self.assertEqual(c.summary()['status'],'response_timeout')

    def test_panic_partial_panic_and_manual_takeover_stop_sequence(self):
        for kind in ['PANIC','PANIC_PARTIAL']:
            c=self.capture();c.observe('EVENT_LOG_NATIVE_EDGE',0)
            self.assertEqual(c.poll(0),'gpu smem')
            c.observe(kind,0.2);c.observe('GPU_SMEM',1)
            self.assertIsNone(c.poll(2))
            self.assertEqual(c.summary()['status'],'panic')
        c=self.capture();c.cancel()
        c.observe('EVENT_LOG_NATIVE_EDGE',1)
        self.assertIsNone(c.poll(2))
        self.assertEqual(c.summary()['status'],'manual_command')

    def test_absolute_window_is_bounded_even_if_response_keeps_arriving(self):
        c=self.capture();c.observe('EVENT_LOG_NATIVE_EDGE',0)
        self.assertEqual(c.poll(0),'gpu smem')
        for now in range(1,50):
            c.observe('GPU_SMEM',now)
            self.assertIsNone(c.poll(now))
        self.assertTrue(c.finished)
        self.assertEqual(c.summary()['attempted'],['gpu smem'])


    def test_old_response_and_duplicate_ack_cannot_start_or_rewind_queue(self):
        c = self.capture()
        c.observe('GPU_SMEM', 0)
        c.observe('EVENT_LOG_NATIVE_EDGE', 1)
        self.assertEqual(c.poll(1), 'gpu smem')
        self.assertIsNone(c.poll(2))
        c.observe('EVENT_LOG_NATIVE_EDGE', 3)
        self.assertIsNone(c.poll(3))
        c.observe('GPU_SMEM', 4)
        self.assertEqual(c.poll(5), 'gpu smd')
        c.observe('GPU_SMEM', 6)
        self.assertIsNone(c.poll(7))
        self.assertIsNone(c.poll(13))
        self.assertEqual(c.summary()['status'], 'response_timeout')

    def test_late_response_cannot_revive_expired_command(self):
        c = self.capture()
        c.observe('EVENT_LOG_NATIVE_EDGE', 0)
        self.assertEqual(c.poll(0), 'gpu smem')
        c.observe('GPU_SMEM', 8)
        self.assertIsNone(c.poll(9))
        self.assertEqual(c.summary()['status'], 'response_timeout')

    def test_fragmented_metadata_retains_exact_byte_offsets_and_raw_input(self):
        parser = serial_events.SerialEvents()
        chunks = [b'boot\r\n[SM', b'EM] mapping_rc=0\r',
                  b'\n[SMD] state=unverified\n']
        original = b''.join(chunks)
        output = [event for chunk in chunks for event in parser.feed(chunk)]
        self.assertEqual(output, [
            'USB_RX+6 GPU_SMEM: [SMEM] mapping_rc=0',
            'USB_RX+27 GPU_SMD: [SMD] state=unverified'])
        self.assertEqual(parser.offset, len(original))
        self.assertEqual(parser.pending, b'')


if __name__ == '__main__':
    unittest.main()

