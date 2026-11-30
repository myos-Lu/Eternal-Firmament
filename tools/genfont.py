#!/usr/bin/env python3
from PIL import Image, ImageDraw, ImageFont

FONT = "/usr/share/fonts/truetype/unifont/unifont.ttf"
OUT = "kernel/include/font8x16.h"

f = ImageFont.truetype(FONT, 16)
glyphs = []
for code in range(0x20, 0x7F):
    im = Image.new("1", (8, 16), 0)
    d = ImageDraw.Draw(im)
    d.text((0, -2), chr(code), font=f, fill=1)
    rows = []
    for y in range(16):
        b = 0
        for x in range(8):
            if im.getpixel((x, y)):
                b |= (0x80 >> x)
        rows.append(b)
    glyphs.append(rows)

lines = ["#ifndef FONT8X16_H", "#define FONT8X16_H", "",
         "static const unsigned char font8x16[95][16] = {"]
for g in glyphs:
    lines.append("    {" + ",".join("0x%02X" % b for b in g) + "},")
lines.append("};")
lines.append("")
lines.append("#endif")
open(OUT, "w").write("\n".join(lines) + "\n")
print("wrote", OUT, len(glyphs))
