"""Regression cases for tools/regress.py.

script items: "line" (Enter appended) | (line, wait) | dict(send=..., wait=..., raw=True)
"""

WIDE = "echo " + "abcdefghij" * 18

CASES = [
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
