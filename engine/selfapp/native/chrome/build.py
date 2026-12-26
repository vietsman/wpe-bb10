#!/usr/bin/env python3
"""Inline chrome assets into index.html.

The engine loads the chrome HTML with loadHtml() from the app package and
does not serve static files, so every image referenced by the template is
embedded as a data: URI in the generated index.html.
"""
import base64
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
TEMPLATE = os.path.join(HERE, "index.template.html")
OUTPUT = os.path.join(HERE, "index.html")
ASSETS = os.path.join(HERE, "assets")

MIME = {".png": "image/png", ".jpg": "image/jpeg", ".jpeg": "image/jpeg", ".gif": "image/gif", ".svg": "image/svg+xml"}


def main():
    with open(TEMPLATE, "r", encoding="utf-8") as handle:
        html = handle.read()

    cache = {}

    def replace(match):
        name = match.group(1)
        if name not in cache:
            path = os.path.join(ASSETS, name)
            if not os.path.isfile(path):
                raise SystemExit("missing chrome asset: " + name)
            ext = os.path.splitext(name)[1].lower()
            with open(path, "rb") as asset:
                data = base64.b64encode(asset.read()).decode("ascii")
            cache[name] = "data:%s;base64,%s" % (MIME.get(ext, "application/octet-stream"), data)
        return cache[name]

    html = re.sub(r"assets/([A-Za-z0-9_.-]+)", replace, html)
    with open(OUTPUT, "w", encoding="utf-8") as handle:
        handle.write(html)
    print("wrote %s (%d bytes, %d assets inlined)" % (OUTPUT, len(html), len(cache)))


if __name__ == "__main__":
    main()
