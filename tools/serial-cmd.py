#!/usr/bin/env python3
"""Send console lines to the logger and print what it answers: serial-cmd.py PORT SECS 'cmd1' 'cmd2' ..."""
import sys, time, serial
port, secs, cmds = sys.argv[1], float(sys.argv[2]), sys.argv[3:]
s = serial.Serial(); s.port, s.baudrate, s.timeout = port, 115200, 0.2
s.dtr = False; s.rts = False; s.open()   # set lines before open: no auto-reset
s.dtr = False; s.rts = False   # don't reset the board
time.sleep(0.3); s.read(4096)
for c in cmds:
    s.write((c + "\n").encode()); time.sleep(0.4)
end = time.time() + secs
while time.time() < end:
    b = s.read(1024)
    if b: sys.stdout.write(b.decode("utf-8", "replace")); sys.stdout.flush()
