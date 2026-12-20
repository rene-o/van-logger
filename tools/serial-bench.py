#!/usr/bin/env python3
"""Keep the logger's USB serial open (opening resets the board), append output to bench.log,
send lines written to the FIFO /tmp/vanlogger.cmd.  echo show > /tmp/vanlogger.cmd"""
import os, sys, time, serial, select
open("/tmp/vanlogger-bench.pid", "w").write(str(os.getpid()))
port = sys.argv[1]; log = open('bench.log', 'a', buffering=1)
fifo = '/tmp/vanlogger.cmd'
if not os.path.exists(fifo): os.mkfifo(fifo, 0o600)
fd = os.open(fifo, os.O_RDONLY | os.O_NONBLOCK)
s = serial.Serial(); s.port, s.baudrate, s.timeout = port, 115200, 0.1
s.dtr = False; s.rts = False; s.open()
buf = b''
while True:
    b = s.read(1024)
    if b:
        log.write(b.decode('utf-8', 'replace'))
    r, _, _ = select.select([fd], [], [], 0)
    if r:
        d = os.read(fd, 1024)
        if d:
            for line in d.decode().splitlines():
                s.write((line.strip() + '\n').encode()); log.write(f'\n>>> {line.strip()}\n')
        else:
            os.close(fd); fd = os.open(fifo, os.O_RDONLY | os.O_NONBLOCK)
