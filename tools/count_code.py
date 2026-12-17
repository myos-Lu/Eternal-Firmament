#!/usr/bin/env python3
import os

ROOTS = ["boot", "kernel", "drivers", "users/public"]
EXTS = (".c", ".h", ".S", ".s", ".ld")
SKIP = {"font_cjk.h", "build_info.h"}


def scan():
    total = 0
    files = 0
    per = {}
    for root in ROOTS:
        lines = 0
        for dp, _dn, fn in os.walk(root):
            for f in fn:
                if not f.endswith(EXTS) or f in SKIP:
                    continue
                with open(os.path.join(dp, f), encoding="utf-8", errors="ignore") as fh:
                    lines += sum(1 for _ in fh)
                files += 1
        per[root] = lines
        total += lines
    return total, files, per


import sys

total, files, per = scan()
out = [
    "#ifndef BUILD_INFO_H",
    "#define BUILD_INFO_H",
    "",
    "#define EF_CODE_LINES %d" % total,
    "#define EF_CODE_FILES %d" % files,
    "#define EF_CODE_BOOT %d" % per.get("boot", 0),
    "#define EF_CODE_KERNEL %d" % per.get("kernel", 0),
    "#define EF_CODE_DRIVERS %d" % per.get("drivers", 0),
    "#define EF_CODE_USER %d" % per.get("users/public", 0),
    "",
    "#endif",
]
text = "\n".join(out) + "\n"
if len(sys.argv) > 1:
    path = sys.argv[1]
    old = ""
    if os.path.exists(path):
        with open(path, encoding="utf-8") as fh:
            old = fh.read()
    if old != text:
        with open(path, "w", encoding="utf-8") as fh:
            fh.write(text)
        print("code count updated: %d lines in %d files" % (total, files))
    else:
        print("code count unchanged: %d lines in %d files" % (total, files))
else:
    print(text)
