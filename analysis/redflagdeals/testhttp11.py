#!/usr/bin/env python3
import sys, os
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
ROOT = os.path.dirname(os.path.abspath(__file__))
class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, fmt, *args):
        sys.stderr.write('REQ ' + (fmt % args) + '\n'); sys.stderr.flush()
    def do_GET(self):
        path = self.path.split('?')[0].lstrip('/')
        fp = os.path.join(ROOT, path)
        try:
            body = open(fp, 'rb').read()
            code = 200
        except Exception:
            body = b'not found'; code = 404
        self.send_response(code)
        self.send_header('Content-Length', str(len(body)))
        ctype = 'image/png' if fp.endswith('.png') else ('text/html' if fp.endswith('.html') else 'application/octet-stream')
        self.send_header('Content-Type', ctype)
        self.end_headers()
        self.wfile.write(body)
if __name__ == '__main__':
    ThreadingHTTPServer(('0.0.0.0', 8130), H).serve_forever()
