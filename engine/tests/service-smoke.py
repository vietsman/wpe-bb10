#!/usr/bin/env python3
"""Smoke test for the BB10 headless WebView service.

Uses only the Python standard library.  It connects the event socket first,
creates a view, loads HTML, waits for DocumentLoadFinished, verifies the
synchronous state, and takes a snapshot.

Usage:
    engine/tests/service-smoke.py --base http://127.0.0.1:18765 --token TOKEN
"""

import argparse
import base64
import json
import os
import socket
import struct
import sys
import time
import urllib.parse
import urllib.request


def call(base, token, method, **params):
    params["method"] = method
    if token:
        params["token"] = token
    data = urllib.parse.urlencode(params).encode()
    request = urllib.request.Request(base + "/call", data=data)
    with urllib.request.urlopen(request, timeout=15) as response:
        return response.read().decode("utf-8", "replace")


def ws_connect(host, port, token):
    sock = socket.create_connection((host, port), timeout=10)
    key = base64.b64encode(os.urandom(16)).decode()
    path = "/events"
    if token:
        path += "?token=" + urllib.parse.quote(token)
    request = (
        f"GET {path} HTTP/1.1\r\n"
        f"Host: {host}:{port}\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        f"Sec-WebSocket-Key: {key}\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n"
    )
    sock.sendall(request.encode())
    data = b""
    while b"\r\n\r\n" not in data:
        chunk = sock.recv(4096)
        if not chunk:
            raise RuntimeError("websocket handshake closed")
        data += chunk
    head, rest = data.split(b"\r\n\r\n", 1)
    status = head.split(b"\r\n", 1)[0]
    if b" 101 " not in status:
        raise RuntimeError("websocket upgrade refused: " + status.decode("utf-8", "replace"))
    return sock, rest


def recv_exact(sock, count, buffer):
    while len(buffer) < count:
        chunk = sock.recv(65536)
        if not chunk:
            raise EOFError("websocket closed")
        buffer += chunk
    return buffer[:count], buffer[count:]


def read_events(sock, buffer, deadline):
    events = []
    while time.monotonic() < deadline:
        sock.settimeout(max(0.1, deadline - time.monotonic()))
        try:
            header, buffer = recv_exact(sock, 2, buffer)
        except (socket.timeout, EOFError):
            break
        opcode = header[0] & 0x0F
        masked = header[1] & 0x80
        length = header[1] & 0x7F
        if length == 126:
            extra, buffer = recv_exact(sock, 2, buffer)
            length = struct.unpack("!H", extra)[0]
        elif length == 127:
            extra, buffer = recv_exact(sock, 8, buffer)
            length = struct.unpack("!Q", extra)[0]
        if masked:
            mask, buffer = recv_exact(sock, 4, buffer)
        payload, buffer = recv_exact(sock, length, buffer)
        if masked:
            payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        if opcode == 1:
            try:
                events.append(json.loads(payload))
            except json.JSONDecodeError:
                events.append({"event": "<invalid>", "value": payload.decode("utf-8", "replace")})
        elif opcode == 8:
            break
    return events, buffer


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--base", default="http://127.0.0.1:18765")
    parser.add_argument("--token", default=os.environ.get("BB10_ENGINE_TOKEN", ""))
    parser.add_argument("--timeout", type=float, default=20.0)
    parser.add_argument("--html", default=(
        '<title>Service smoke</title>'
        '<body style="margin:0;background:#103050;color:white;font:40px sans-serif">'
        '<h1>Service smoke</h1><div style="width:300px;height:200px;background:#e0a040"></div>'
        '</body>'))
    args = parser.parse_args()

    parsed = urllib.parse.urlparse(args.base)
    host = parsed.hostname or "127.0.0.1"
    port = parsed.port or 80

    sock, buffer = ws_connect(host, port, args.token)
    view_id = call(args.base, args.token, "create").strip()
    if not view_id.isdigit():
        raise RuntimeError("create failed: " + view_id)

    result = call(args.base, args.token, "loadHtml", id=view_id, arg1=args.html).strip()
    if result != "OK":
        raise RuntimeError("loadHtml failed: " + result)

    events, _ = read_events(sock, buffer, time.monotonic() + args.timeout)
    state = json.loads(call(args.base, args.token, "getState", id=view_id))
    snapshot = call(args.base, args.token, "snapshot", id=view_id).strip()

    print("view:", view_id)
    print("state:", json.dumps(state, sort_keys=True))
    print("snapshot:", snapshot)
    for event in events:
        print("event:", json.dumps(event, sort_keys=True))

    names = {event.get("event") for event in events}
    failures = []
    if state.get("title") != "Service smoke":
        failures.append("title did not update")
    if state.get("loading"):
        failures.append("state still loading")
    if abs(float(state.get("progress", 0)) - 1.0) > 0.001:
        failures.append("progress did not reach 1.0")
    if not snapshot or snapshot.startswith("ERR"):
        failures.append("snapshot failed: " + snapshot)
    for required in ("Created", "DocumentLoadFinished", "PropertyTitleEvent"):
        if required not in names:
            failures.append("missing event: " + required)
    if failures:
        print("FAIL:", "; ".join(failures), file=sys.stderr)
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
