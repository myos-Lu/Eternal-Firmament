#!/usr/bin/env python3
import re

HEX = "/tmp/tools/usr/share/unifont/unifont.hex"
SRC = ["kernel/sys/i18n.c", "kernel/ki/main.c", "kernel/gfx/wm.c",
       "users/public/shell_user.c"]


def wanted():
    chars = set()
    for path in SRC:
        try:
            text = open(path, encoding="utf-8").read()
        except OSError:
            continue
        for lit in re.findall(r'"((?:[^"\\]|\\.)*)"', text):
            for ch in lit:
                if ord(ch) >= 0x80:
                    chars.add(ch)
    return sorted(chars)


def load_hex():
    table = {}
    for line in open(HEX, encoding="utf-8"):
        line = line.strip()
        if not line or ":" not in line:
            continue
        cp, bits = line.split(":", 1)
        table[int(cp, 16)] = bits
    return table


def rows_of(bits):
    if len(bits) == 32:
        return [(int(bits[i * 2:(i + 1) * 2], 16) << 8) for i in range(16)]
    if len(bits) == 64:
        return [int(bits[i * 4:(i + 1) * 4], 16) for i in range(16)]
    return None


def main():
    table = load_hex()
    chars = wanted()
    entries = []
    missing = []
    for ch in chars:
        bits = table.get(ord(ch))
        rows = rows_of(bits) if bits else None
        if rows is None:
            missing.append(ch)
            continue
        entries.append((ord(ch), rows))
    entries.sort()

    out = ["#ifndef FONT_CJK_H", "#define FONT_CJK_H", '#include "efk.h"', "",
           "struct cjk_glyph { unsigned int cp; unsigned short rows[16]; };", "",
           "static const struct cjk_glyph font_cjk[] = {"]
    for cp, rows in entries:
        out.append("    {0x%04X, {%s}}," % (cp, ", ".join("0x%04X" % r for r in rows)))
    out.append("};")
    out.append("")
    out.append("#define FONT_CJK_COUNT ((int)(sizeof(font_cjk) / sizeof(font_cjk[0])))")
    out.append("")
    out.append("#endif")
    open("kernel/include/font_cjk.h", "w", encoding="utf-8").write("\n".join(out) + "\n")
    print("glyphs: %d  missing: %s" % (len(entries), "".join(missing) or "none"))


main()
