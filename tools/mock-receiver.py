#!/usr/bin/env python3
"""Bench stand-in for the Apps Script: accepts the logger's POSTs, saves them, answers {"ok":true}.
LAN only, temporary: mock-receiver.py <your LAN IP> 8190 (writes mock-received.jsonl here)"""
import json, sys, os
from http.server import BaseHTTPRequestHandler, HTTPServer
out = open('mock-received.jsonl', 'a', buffering=1)
class H(BaseHTTPRequestHandler):
    def do_POST(self):
        body = self.rfile.read(int(self.headers.get('Content-Length', 0)))
        try:
            j = json.loads(body); n = len(j.get('rows', [])); ok = j.get('token') == 'benchtest'
        except Exception as e:
            j, n, ok = {'error': str(e), 'raw': body[:200].decode('utf-8', 'replace')}, 0, False
        out.write(json.dumps(j) + '\n')
        r = json.dumps({'ok': ok, 'n': n} if ok else {'ok': False, 'error': 'bad token or json'}).encode()
        self.send_response(200); self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(r))); self.end_headers(); self.wfile.write(r)
    def log_message(self, *a): pass
HTTPServer((sys.argv[1], int(sys.argv[2])), H).serve_forever()
