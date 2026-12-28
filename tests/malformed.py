#!/usr/bin/env python3
"""Sends malformed input to a running server, then checks it still answers. Usage: malformed.py PORT"""
import base64, json, os, random, socket, struct, sys
from concurrent.futures import ThreadPoolExecutor
port = int(sys.argv[1]); b = lambda n: base64.b64encode(os.urandom(n)).decode()
def frame(t, body): return struct.pack(">IB", len(body) + 1, t) + body
def hello(**k): return json.dumps({"v": 1, "alg": "X25519-MLKEM768/AES-256-GCM", "mode": "device", "x": b(32), "ek": base64.b64encode(bytes(1184)).decode(), "commit": b(32), **k}).encode()
def talk(data, reply=False):
    with socket.create_connection(("127.0.0.1", port), 5) as s:
        s.settimeout(5)
        try:
            s.sendall(data)
            if not reply: s.shutdown(socket.SHUT_WR)
            return s.recv(65536)
        except OSError: return b""  # the server hung up, as it should
def case(i):
    r = random.Random(i); good = frame(1, hello())
    return [os.urandom(r.randrange(1, 300)), struct.pack(">I", r.choice([0, 1, 2**32 - 1, 65537])) + os.urandom(20), good[:r.randrange(len(good))],
            frame(r.choice([0, 2, 3, 9]), hello()), frame(1, hello(x=b(r.randrange(64)))), frame(1, hello(ek=b(r.randrange(1300)))), frame(1, hello(x=base64.b64encode(bytes(32)).decode())),
            frame(1, hello(v=r.choice([0, "1", None]))), frame(1, b"[" * r.randrange(1, 60000)), good + frame(1, json.dumps({"v": 1, "sid": b(16), "payload": b(400)}).encode())][i % 10]
with ThreadPoolExecutor(16) as p: list(p.map(lambda i: talk(case(i)), range(1000)))
assert talk(frame(1, hello()), True), "server no longer answers"
print("1000 malformed messages sent; server still answers")
