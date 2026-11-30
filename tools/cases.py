"""Regression cases for tools/regress.py.

script items: "line" (Enter appended) | (line, wait) | dict(send=..., wait=..., raw=True)
"""

WIDE = "echo " + "abcdefghij" * 18

CASES = [
    {
        "name": "ahci",
        "machine": "q35",
        "script": ["df", "mkdir q35d", "write q35d/a.txt hello-ahci",
                   "cat q35d/a.txt", "cp q35d/a.txt q35d/b.txt", "ls q35d",
                   "echo AHCI-OK"],
        "assert": ["EF-FS: data disk index", "blocks  total 16384",
                   "hello-ahci", "AHCI-OK"],
        "settle": 1.2,
    },
    {
        "name": "astping",
        "script": [("astping", 2.0), ("ast", 1.0)],
        "assert": ["astping 10.0.2.2 ok  ASTS over ICMP", "ast  ready  suite"],
        "extra": ["-netdev", "user,id=n0", "-device", "rtl8139,netdev=n0"],
    },
    {
        "name": "base",
        "script": [("help", 1.6), ("df", 1.0), ("ls", 1.0), ("ef -a", 2.0)],
        "assert": ["Eternal Firmament OS shell (ring3)", "blocks  total 16384",
                   "ef> ", "write [-a] <file> <text>"],
    },
    {
        "name": "wide-line",
        "script": [(WIDE, 2.0), ("df", 1.0)],
        "assert": ["abcdefghij" * 18, "blocks  total 16384"],
    },
    {
        "name": "editor",
        "script": [
            ("edit t.txt", 1.2),
            {"send": "hello", "wait": 0.35},
            {"send": "\r", "wait": 0.35},
            {"send": "world", "wait": 0.35},
            {"send": "\x13", "wait": 0.6},
            {"send": "\x11", "wait": 0.8},
            ("cat t.txt", 1.2),
        ],
        "assert": ["hello\nworld", "edit: saved t.txt"],
    },
]

CASES.append({
    "name": "copy-move",
    "script": [
        ("write a.txt 0123456789", 1.0),
        ("cp a.txt b.txt", 1.2),
        ("cat b.txt", 1.0),
        ("mv b.txt c.txt", 1.2),
        ("cat c.txt", 1.0),
        ("mkdir d1", 0.8),
        ("mkdir d1/d2", 0.8),
        ("write d1/d2/e.txt nested", 1.0),
        ("rm d1", 0.8),
        ("cp d1/d2/e.txt f.txt", 1.2),
        ("cat f.txt", 1.0),
        ("rm -r d1", 1.4),
        ("ls", 1.2),
        ("df", 1.0),
    ],
    "assert": ["0123456789", "rm: d1 is a directory (use -r)",
               "copied 7 bytes to f.txt", "nested"],
})

CASES.append({
    "name": "tab-path",
    "script": [
        ("write xy.txt hello", 1.0),
        {"send": "cat x", "wait": 0.5},
        {"send": "\t", "wait": 0.6},
        {"send": "\r", "wait": 1.2},
    ],
    "assert": ["wrote 6 bytes", "hello"],
})

CASES.append({
    "name": "net",
    "extra": ["-netdev", "user,id=n0", "-device", "rtl8139,netdev=n0"],
    "script": [("net", 1.2), ("ping 10.0.2.2", 2.5)],
    "assert": ["gateway ping ok", "rtl8139 up", "link up", "ping 10.0.2.2 ok"],
})

CASES.append({
    "name": "ast",
    "extra": ["-netdev", "user,id=n0", "-device", "rtl8139,netdev=n0"],
    "script": [("ast", 1.2), ("ping 10.0.2.2", 2.5)],
    "assert": ["ASTS: codec ok", "ASTS: level guard ok", "ASTS: suite select ok",
               "ast  ready  suite AES-256-GCM"],
})

import threading
import socket

def _udp_echo():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", 9999))
    while True:
        try:
            d, a = s.recvfrom(2048)
            s.sendto(b"echo:" + d, a)
        except Exception:
            return

import http.server
import socketserver

def _http_srv():
    class H(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            body = b"EF-OS-TCP-BODY-OK\n"
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        def log_message(self, *a):
            pass
    socketserver.TCPServer.allow_reuse_address = True
    with socketserver.TCPServer(("0.0.0.0", 9090), H) as httpd:
        httpd.serve_forever()

threading.Thread(target=_udp_echo, daemon=True).start()
threading.Thread(target=_http_srv, daemon=True).start()

CASES.append({
    "name": "dns",
    "extra": ["-netdev", "user,id=n0", "-device", "rtl8139,netdev=n0"],
    "script": [("dns example.com", 4.0)],
    "assert": ["dns example.com -> "],
})

CASES.append({
    "name": "udp",
    "extra": ["-netdev", "user,id=n0", "-device", "rtl8139,netdev=n0"],
    "script": [("udp 10.0.2.2 9999 ping-udp", 4.0)],
    "assert": ["udp reply echo:ping-udp"],
})

CASES.append({
    "name": "http",
    "extra": ["-netdev", "user,id=n0", "-device", "rtl8139,netdev=n0"],
    "script": [("http 10.0.2.2:9090 /index.html", 6.0)],
    "assert": ["status 200", "EF-OS-TCP-BODY-OK"],
})

CASES.append({
    "name": "rtc",
    "extra": ["-net", "none"],
    "script": [("ef", 1.2)],
    "assert": ["rtc  "],
})

CASES.append({
    "name": "gfx",
    "no_fs": True,
    "extra": ["-net", "none"],
    "monitor": True,
    "screendump": "/tmp/regress-gfx.ppm",
    "script": [("help", 1.6), ("df", 1.2), ("gui", 1.5)],
    "assert": ["Eternal Firmament OS", "ef> "],
    "settle": 2.0,
})
