#!/usr/bin/env python3
"""Tiny caching reverse proxy for rendering redflagdeals.com on the BB10 phone.

Serves the homepage with all asset URLs rewritten to http://192.168.0.100:8124/proxy?url=...
so the phone only talks HTTP to the Mac, while the Mac fetches the original assets.
"""
import html
import re
import sys
import threading
import time
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

LISTEN = ("0.0.0.0", 8124)
BASE = "https://www.redflagdeals.com/"
PROXY_BASE = "http://192.168.0.100:8124/proxy?url="
CACHE_DIR = Path("/private/var/folders/d8/kz51znwj0vs64fkrf0lynz000000gn/T/opencode/rfd-cache")
CACHE_DIR.mkdir(parents=True, exist_ok=True)
cache_lock = threading.Lock()
UA = "curl/8.7.1"

def fetch(url: str, timeout=15):
    key = __import__("hashlib").sha1(url.encode()).hexdigest()
    meta = CACHE_DIR / (key + ".meta")
    data = CACHE_DIR / (key + ".body")
    with cache_lock:
        if meta.exists() and data.exists():
            try:
                ctype = meta.read_text().split("\n", 1)[0]
                return ctype, data.read_bytes()
            except Exception:
                pass
    req = urllib.request.Request(url, headers={
        "User-Agent": UA,
        "Accept": "*/*",
        "Accept-Encoding": "identity",
    })
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        ctype = resp.headers.get("Content-Type", "application/octet-stream")
        body = resp.read()
    with cache_lock:
        try:
            data.write_bytes(body)
            meta.write_text(ctype + "\n")
        except Exception:
            pass
    return ctype, body

def proxy_url(absurl: str) -> str:
    return PROXY_BASE + urllib.parse.quote(absurl, safe="")

def rewrite_css(css: str, base: str) -> str:
    def repl(m):
        raw = m.group(1).strip().strip('"\'')
        low = raw.lower()
        if not raw or low.startswith(("data:", "http://192.168.0.100:8124/", "#")):
            return m.group(0)
        u = urllib.parse.urljoin(base, raw)
        if not u.startswith(("http://", "https://")):
            return m.group(0)
        return "url(" + proxy_url(u) + ")"
    css = re.sub(r"url\(\s*([^)]+?)\s*\)", repl, css)
    def imp(m):
        raw = m.group(1).strip().strip('"\'')
        u = urllib.parse.urljoin(base, raw)
        return '@import "' + proxy_url(u) + '"'
    css = re.sub(r'@import\s+(?:url\()?\s*["\']([^"\']+)["\']\s*\)?', imp, css)
    return css

ATTR_RE = re.compile(r'''(\b(?:src|href|data-src|data-original|poster|data-bg|data-lazy-src)\s*=\s*)(?:"([^"]*)"|'([^']*)'|([^\s>]+))''', re.I)

def rewrite_html(text: str) -> str:
    # Strip scripts entirely: page content is server-rendered and JS execution
    # on the BB10 JSC is slow; static rendering is enough for screenshots.
    text = re.sub(r"<script\b[^>]*>.*?</script>", "", text, flags=re.I | re.S)
    text = re.sub(r"<script\b[^>]*/\s*>", "", text, flags=re.I)

    def attr_repl(m):
        prefix = m.group(1)
        val = m.group(2) if m.group(2) is not None else (m.group(3) if m.group(3) is not None else m.group(4))
        low = val.strip().lower()
        if not val or low.startswith(("data:", "javascript:", "#", "mailto:", "tel:", "blob:")):
            return m.group(0)
        if "192.168.0.100:8124" in val:
            return m.group(0)
        u = urllib.parse.urljoin(BASE, html.unescape(val.strip()))
        if not u.startswith(("http://", "https://")):
            return m.group(0)
        return prefix + '"' + html.escape(proxy_url(u), quote=True) + '"'
    text = ATTR_RE.sub(attr_repl, text)

    def srcset_repl(m):
        prefix = m.group(1); val = m.group(2)
        if "192.168.0.100:8124" in val:
            return m.group(0)
        parts = []
        for item in val.split(","):
            item = item.strip()
            if not item:
                continue
            bits = item.split()
            u = bits[0]
            if u.startswith(("data:", "http://192.168.0.100:8124")):
                parts.append(item)
                continue
            absu = urllib.parse.urljoin(BASE, u)
            parts.append(" ".join([proxy_url(absu)] + bits[1:]))
        return prefix + '"' + html.escape(", ".join(parts), quote=True) + '"'
    text = re.sub(r'(\bsrcset\s*=\s*)"([^"]*)"', srcset_repl, text, flags=re.I)

    # Rewrite inline <style> blocks.
    def style_repl(m):
        return m.group(1) + rewrite_css(m.group(2), BASE) + m.group(3)
    text = re.sub(r"(<style\b[^>]*>)(.*?)(</style>)", style_repl, text, flags=re.I | re.S)
    return text

_home_lock = threading.Lock()

def get_home():
    ctype, body = fetch(BASE)
    text = body.decode("utf-8", errors="replace")
    return rewrite_html(text)

class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        sys.stderr.write("%s - %s\n" % (self.address_string(), fmt % args))
        sys.stderr.flush()

    def do_GET(self):
        p = urllib.parse.urlparse(self.path)
        try:
            if p.path == "/proxy":
                q = urllib.parse.parse_qs(p.query)
                url = q.get("url", [""])[0]
                if not url.startswith(("http://", "https://")):
                    self.send_error(400)
                    return
                ctype, body = fetch(url)
                if "text/css" in ctype.lower() or url.split("?")[0].endswith(".css"):
                    body = rewrite_css(body.decode("utf-8", errors="replace"), url).encode("utf-8")
                    ctype = "text/css; charset=utf-8"
                if "image/" not in ctype.lower() and not ctype.lower().startswith("font/"):
                    # For HTML fragments or JS not needed, keep as is.
                    pass
                self.send_response(200)
                self.send_header("Content-Type", ctype)
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "max-age=3600")
                self.end_headers()
                self.wfile.write(body)
            else:
                text = get_home()
                body = text.encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
        except Exception as e:
            try:
                self.send_error(502, str(e)[:200])
            except Exception:
                pass

if __name__ == "__main__":
    ThreadingHTTPServer.allow_reuse_address = True
    srv = ThreadingHTTPServer(LISTEN, Handler)
    srv.serve_forever()
