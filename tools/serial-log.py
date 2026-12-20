#!/usr/bin/env python3
"""Read the logger's USB serial output for N seconds (optionally reset it first). Read-only except the reset."""
import sys, time, serial
port = sys.argv[1]; secs = float(sys.argv[2]); reset = len(sys.argv) > 3 and sys.argv[3] == "reset"
s = serial.Serial(); s.port, s.baudrate, s.timeout = port, 115200, 0.2
s.dtr = False; s.rts = False; s.open()   # set lines before open: no auto-reset
s.dtr = False; s.rts = False   # opening the port asserts RTS = holds the ESP in reset
if reset:
    s.dtr = False; s.rts = True; time.sleep(0.1); s.rts = False
end = time.time() + secs
while time.time() < end:
    b = s.read(512)
    if b: sys.stdout.write(b.decode("utf-8", "replace")); sys.stdout.flush()
