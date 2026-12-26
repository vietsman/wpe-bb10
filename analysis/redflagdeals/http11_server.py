from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
FILES={'/simple.html':(b'<!doctype html><html><head><title>HTTP11 TEST</title><link rel=stylesheet href="/simple.css"></head><body><h1>HTTP11 TEST</h1></body></html>','text/html'),
'/simple.css':(b'body{background:#00ccff}','text/css')}
class H(BaseHTTPRequestHandler):
    protocol_version='HTTP/1.1'
    def log_message(self, fmt, *args): pass
    def do_GET(self):
        body,ct=FILES.get(self.path.split('?')[0],(b'not found','text/plain'))
        self.send_response(200 if self.path.split('?')[0] in FILES else 404)
        self.send_header('Content-Type',ct)
        self.send_header('Content-Length',str(len(body)))
        self.end_headers()
        self.wfile.write(body)
if __name__=='__main__': ThreadingHTTPServer(('0.0.0.0',8127),H).serve_forever()
