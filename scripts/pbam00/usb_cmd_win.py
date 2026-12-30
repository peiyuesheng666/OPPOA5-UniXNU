"""Send an interactive command to the live PBAM00 USB CDC-ACM debug console.
Usage: python usb_cmd_win.py <tag> "<command>" [wait_sec]
"""
from pathlib import Path
import sys
import time

R = Path(r"C:\Users\Dev裴月笙\Documents\ChatGPT\OPPOA5iOS")
tag = sys.argv[1]
cmd = sys.argv[2]
wait_s = float(sys.argv[3]) if len(sys.argv) > 3 else 1.8

log_p = R / "out" / "live" / f"{tag}-usb-serial.log"
cmd_p = log_p.with_suffix(".cmd")
start_sz = log_p.stat().st_size if log_p.exists() else 0

cmd_p.parent.mkdir(parents=True, exist_ok=True)
cmd_p.write_text(cmd.strip() + "\n", encoding="utf-8")

time.sleep(wait_s)
if log_p.exists():
    data = log_p.read_bytes()
    tail = data[start_sz:]
    print(tail.decode("utf-8", errors="replace"), end="", flush=True)
else:
    print("LOG_NOT_FOUND", flush=True)
