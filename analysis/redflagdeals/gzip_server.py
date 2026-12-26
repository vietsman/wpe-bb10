#!/usr/bin/env python3
import gzip, random, string
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
random.seed(1)
words = [''.join(random.choice(string.ascii_lowercase) for _ in range(6)) for _ in range(2000)]
body = '<!doctype html><html><head><title>GZIP BIG TEST</title><link rel="stylesheet" href="http://192.168.0.100:8123/simple.css"></head><body><h1>GZIP BIG</h1>' + ''.join('<p>' + ' '.join(random.choice(words) for _ in range(100)) + '</p>\n' for _ in range(500)) + '</body></html>'
raw = body.encode()
gz = gzip.compress(raw, 6)
print('raw', len(raw), 'gz', len(gz), flush=True)
class H(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass
    def do_GET(self):
        self.send_response(200)
        self.send_header('Content-Type', 'text/html; charset=utf-8')
        self.send_header('Content-Encoding', 'gzip')
        self.send_header('Content-Length', str(len(gz)))
        self.end_headers()
        self.wfile.write(gz)
if __name__ == '__main__':
    ThreadingHTTPServer(('0.0.0.0', 8125), H).serve_forever()
