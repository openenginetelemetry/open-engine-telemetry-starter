"""Save what the logger sends over USB as a log, for as long as you say. Needs pyserial: pip install pyserial

python tools/capture.py /dev/ttyUSB0 10 drive.oet     (COM3 on Windows, /dev/cu.usbserial-... on a Mac)
"""
import sys
import time

import serial

if len(sys.argv) != 4:
    sys.exit(__doc__)
port, seconds, path = sys.argv[1], float(sys.argv[2]), sys.argv[3]

# What the chip prints as it starts isn't part of the log, so begin at the first description. A "?" asks for one.
lines = 0
with serial.serial_for_url(port, 115200, timeout=0.5) as device, open(path, "wb") as log:
    end = time.monotonic() + seconds
    asked = 0.0
    rest = b""
    while time.monotonic() < end:
        if not lines and time.monotonic() - asked > 1:
            device.write(b"?")
            asked = time.monotonic()
        rest += device.read(device.in_waiting or 1)
        *whole, rest = rest.split(b"\n")
        for line in whole:
            if lines or line.startswith(b'{"oet"'):
                log.write(line.rstrip(b"\r") + b"\n")
                lines += 1

if not lines:
    sys.exit(f"Nothing in {seconds:g} s. Check the port, that no other program has it open, and that the logger is running.")
print(f"{lines} lines in {path}")
