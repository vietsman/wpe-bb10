import gzip
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
raw=Path('analysis/redflagdeals/rfd_host.html').read_bytes()
gz=gzip.compress(raw,6)
print('raw',len(raw),'gz',len(gz),flush=True)
class H(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args): pass
    def do_GET(self):
        self.send_response(200)
        self.send_header('Content-Type','text/html; charset=UTF-8')
        self.send_header('Content-Encoding','gzip')
        self.send_header('Content-Length',str(len(gz)))
        self.end_headers()
        self.wfile.write(gz)
ThreadingHTTPServer(('0.0.0.0',8128),H).serve_forever()
