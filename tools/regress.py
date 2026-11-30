#!/usr/bin/env python3
"""Scripted regression for Eternal Firmament OS.

Boots qemu, feeds a case script over the serial console, and asserts on the
captured output. Every case starts from a copy of the pristine data image.

usage: tools/regress.py [-k SUBSTR] [-v]
"""
import argparse
import os
import shutil
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BOOT_WAIT = 7.0

BASE = [
    "qemu-system-x86_64", "-m", "256M",
    "-drive", "if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd",
    "-drive", "file=%s/disk.img,format=raw,if=ide,file.locking=off" % ROOT,
]


def run_case(case, keep_image=False):
    img = "/tmp/regress-%s.img" % case["name"]
    shutil.copyfile(os.path.join(ROOT, case.get("image", "fs.img")), img)
    varsf = os.path.join(ROOT, "OVMF_VARS.fd")
    if case.get("machine") == "q35":
        varsf = os.path.join(ROOT, "OVMF_VARS_Q35.fd")
        if not os.path.exists(varsf):
            shutil.copyfile("/usr/share/OVMF/OVMF_VARS_4M.fd", varsf)
    cmd = BASE + ["-machine", case.get("machine", "pc"),
                  "-drive", "if=pflash,format=raw,file=%s" % varsf,
                  "-drive", "file=%s,format=raw,if=ide,file.locking=off" % img,
                  "-serial", "stdio", "-display", "none"]
    cmd += case.get("extra", ["-net", "none"])

    logf = "/tmp/regress-%s.log" % case["name"]
    out = open(logf, "wb")
    p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=out,
                         stderr=subprocess.STDOUT, cwd=ROOT)
    time.sleep(BOOT_WAIT)
    if case.get("via_shell"):
        deadline = time.time() + 45
        booted = False
        while time.time() < deadline:
            time.sleep(0.4)
            if not os.path.exists(logf):
                continue
            data = open(logf, "rb").read()
            if b"Shell>" in data:
                time.sleep(1.0)
                p.stdin.write(b"fs0:\\EFI\\BOOT\\BOOTX64.EFI\r")
                p.stdin.flush()
                booted = True
                time.sleep(6.0)
                break
        if not booted:
            print("[FAIL] %-18s no uefi shell prompt" % case["name"])
    try:
        for item in case["script"]:
            if isinstance(item, dict):
                p.stdin.write(item.get("send", item.get("raw", "")).encode())
                p.stdin.flush()
                time.sleep(item.get("wait", 0.6))
                continue
            if isinstance(item, tuple):
                text, wait = item
            else:
                text, wait = item, 0.6
            p.stdin.write((text + "\r").encode())
            p.stdin.flush()
            time.sleep(wait)
        time.sleep(case.get("settle", 0.8))
    finally:
        p.kill()
        out.close()

    raw = open(logf, "rb").read().replace(b"\x00", b"").decode("utf-8", "replace").replace("\r", "")
    results = []
    for a in case.get("assert", []):
        if isinstance(a, tuple):
            kind, needle = a
        else:
            kind, needle = "in", a
        if kind == "in":
            ok = needle in raw
        elif kind == "not":
            ok = needle not in raw
        elif kind == "count":
            n, needle = needle
            ok = raw.count(needle) == n
        else:
            raise SystemExit("bad assert %r" % (a,))
        results.append((ok, "%s %r" % (kind, needle)))

    ok_all = all(r[0] for r in results)
    print("[%s] %-18s %5d bytes  %s" % ("PASS" if ok_all else "FAIL", case["name"],
                                       len(raw), "; ".join(
                                           ("ok " if r[0] else "XX ") + r[1] for r in results)))
    if not ok_all or case.get("show"):
        for line in raw.split("\n")[-40:]:
            print("   | " + line)
    if not keep_image and os.path.exists(img):
        os.remove(img)
    return ok_all


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-k", default=None, help="only cases whose name contains this")
    args = ap.parse_args()

    from cases import CASES  # noqa: E402  (sibling module)
    picked = [c for c in CASES if not args.k or args.k in c["name"]]
    if not picked:
        print("no case matched")
        return 2
    failed = 0
    for c in picked:
        if not run_case(c):
            failed += 1
    print("%d/%d cases passed" % (len(picked) - failed, len(picked)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
