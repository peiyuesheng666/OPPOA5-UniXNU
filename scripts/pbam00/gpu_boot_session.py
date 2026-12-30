"""One attended boot: firmware uploader owns COM, then a passive log monitor.

No flashing/rebooting, active reconnect, GPU staging or implicit firmware retry.
The caller must have checked candidate, current attendance, identity and pstore.
"""
import time
try:
    from . import gpu_firmware_upload_win as upload
    from .gpu_firmware_upload import validate_firmware
except ImportError:
    import gpu_firmware_upload_win as upload
    from gpu_firmware_upload import validate_firmware


def watch_boot_with_upload(baseline, log_path, stop, result, *, files, evidence,
                           monitor, duration=700.0, clock=time.monotonic,
                           sleep=time.sleep):
    if not 3 <= duration <= 720:
        raise ValueError('Invalid boot-session deadline')
    validate_firmware(files)  # Both pins before any port discovery/open.
    deadline = clock() + duration
    result['gpu_firmware_install'] = {'status': 'NOT_ATTEMPTED'}
    while not stop[0] and clock() < deadline:
        port = monitor.find_pbam_com_port(baseline)
        if port:
            result['found_port'] = port
            remaining = deadline - clock()
            if remaining < 3:
                return
            folder = upload.evidence_directory(evidence)
            installed = upload.run(files, folder, monitor,
                session_timeout=min(240.0, remaining), cancelled=lambda: bool(stop[0]))
            result['gpu_firmware_install'] = installed
            result['gpu_firmware_evidence'] = str(folder)
            result['bytes'] += installed.get('rx_bytes', 0)
            # Reporting follows COM release, never extends the uploader's lease.
            upload.record_result(folder, installed)
            if not installed.get('com_closed'):
                result['error'] = 'Uploader COM release not confirmed; do not open another owner'
                return
            # No second upload attempt, even if the first one failed. Passive
            # reconnects may preserve diagnostics but cannot replay commands.
            remaining = deadline - clock()
            if not stop[0] and remaining > 0:
                monitor.watch_boot(baseline, log_path, stop, result,
                                   trace=False, duration=remaining, passive=True)
            return
        sleep(0.2)
