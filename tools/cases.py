"""Regression cases for tools/regress.py. One dict per case."""

WIDE = "echo " + "abcdefghij" * 18   # 184 chars, longer than the 128 B line of old builds

CASES = [
    {
        "name": "base",
        "script": [("help", 1.6), ("df", 1.0), ("ls", 1.0), ("ef -a", 2.0)],
        "assert": ["Eternal Firmament OS shell (ring3)", "blocks  total 16384",
                   "write [-a] <file> <text>", "edit <file>"],
    },
    {
        "name": "wide-line",
        "script": [(WIDE, 2.0), ("df", 1.0)],
        "assert": ["abcdefghij" * 18, "blocks  total 16384"],
        "max_bytes": 9000,
    },
    {
        "name": "editor",
        "script": [
            ("edit e.txt", 1.8),
            ("hello", 1.0),
            ("world", 1.0),
            {"raw": "\x13", "wait": 1.0},
            {"raw": "\x11", "wait": 1.2},
            ("cat e.txt", 1.0),
        ],
        "assert": ["edit: saved e.txt", "hello", "world"],
    },
]
