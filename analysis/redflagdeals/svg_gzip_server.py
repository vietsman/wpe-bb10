from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
GZ=Path('analysis/redflagdeals/openpass.svg.gz').read_bytes()
class H(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args): pass
    def do_GET(self):
        self.send_response(200)
        self.send_header('Content-Type','image/svg+xml')
        self.send_header('Content-Encoding','gzip')
        self.send_header('Content-Length',str(len(GZ)))
        self.end_headers()
        self.wfile.write(GZ)
if __name__=='__main__': ThreadingHTTPServer(('0.0.0.0',8126),H).serve_forever()
