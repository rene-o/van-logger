#!/usr/bin/env python3
"""BENCH ONLY: fake Wi-Fi ELM327 (TCP) like the cheap dongles. Engine on 4 min / off 4 min.
fake-elm.py IP [IP...]  (port 35000)"""
import socket, sys, threading, time
T0 = time.time()
def on(): return int((time.time() - T0) // 240) % 2 == 0
def answer(c):
    c = c.upper().replace(' ', '')
    s = int(time.time())
    if c == 'ATZ': return '\r\rELM327 v1.5', True
    if c == 'ATE0': return 'OK', False
    if c == 'ATI': return 'ELM327 v1.5', None
    if c == 'ATRV': return ('14.2V' if on() else '12.5V'), None
    if c == 'ATDPN': return 'A6', None
    if c.startswith('AT'): return 'OK', None
    if not on(): return ('SEARCHING...\rUNABLE TO CONNECT' if c == '0100' else 'NO DATA'), None
    rpm = (1500 + (s % 30) * 40) * 4
    m = {'0100': '41 00 BE 3F A8 13', '0120': '41 20 80 01 A0 00', '010C': f'41 0C {rpm >> 8:02X} {rpm & 255:02X}',
         '010D': f'41 0D {60 + s % 40:02X}', '0104': '41 04 64', '0105': '41 05 7B', '010F': '41 0F 37',
         '0110': '41 10 03 E8', '0111': '41 11 33', '011F': f'41 1F {(s >> 8) & 255:02X} {s & 255:02X}',
         '0101': '41 01 81 07 65 00', '03': '43 01 01 33'}
    return m.get(c, 'NO DATA'), None
def client(conn, addr):
    echo, buf = True, b''
    print(time.strftime('%H:%M:%S'), 'client', addr, 'engine', 'on' if on() else 'off', flush=True)
    with conn:
        while True:
            d = conn.recv(256)
            if not d: break
            buf += d
            while b'\r' in buf:
                line, buf = buf.split(b'\r', 1)
                c = line.decode(errors='replace').strip()
                a, e = answer(c)
                out = (c + '\r' if echo else '') + a + '\r\r>'
                if e is not None: echo = e
                conn.sendall(out.encode())
def serve(ip):
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind((ip, 35000)); s.listen(2)
    while True:
        c, a = s.accept(); threading.Thread(target=client, args=(c, a), daemon=True).start()
for ip in sys.argv[1:]: threading.Thread(target=serve, args=(ip,), daemon=True).start()
while True: time.sleep(60)
