#!/usr/bin/env python3
"""Turn the Cinzel font into the small glyph tables the board draws with.

Only needed if you want another font or size:
    pip install pillow fonttools brotli
    python3 tools/bake_glyphs.py Cinzel.woff2 components/cerberus/glyphs.h
"""
import io, sys
from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFont

CHARS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,!?'-:&/%"
SIZES = [("BIG", 21), ("SMALL", 16)]
SS = 8  # drawn 8 times larger, then averaged down

def load(path):
    f = TTFont(path)
    f.flavor = None
    b = io.BytesIO(); f.save(b)
    return b.getvalue()

def main(src, dst):
    data = load(src)
    out = ["// Made by tools/bake_glyphs.py from Cinzel (SIL Open Font License 1.1).",
           "// Copyright 2020 The Cinzel Project Authors (https://github.com/NDISCOVER/Cinzel)",
           "#pragma once", "#include <cstdint>", "",
           "namespace hound_core {", "",
           "struct Glyph { char c; uint8_t w, h; int8_t left, top; uint8_t adv4; uint16_t at; };", ""]
    for name, px in SIZES:
        font = ImageFont.truetype(io.BytesIO(data), px * SS)
        blob, rows = bytearray(), []
        cap = None
        for c in CHARS:
            box = font.getbbox(c, anchor="ls")
            x0 = (box[0] // SS) - 1; y0 = (box[1] // SS) - 1
            x1 = -(-box[2] // SS) + 1; y1 = -(-box[3] // SS) + 1
            w, h = x1 - x0, y1 - y0
            im = Image.new("L", (w * SS, h * SS), 0)
            ImageDraw.Draw(im).text((-x0 * SS, -y0 * SS), c, fill=255, font=font, anchor="ls")
            im = im.resize((w, h), Image.BOX)
            rows.append((c, w, h, x0, y0, round(font.getlength(c) / SS * 4), len(blob)))
            blob += im.tobytes()
            if c == "H": cap = -box[1] / SS
        esc = lambda ch: "\\'" if ch == "'" else ch
        out.append(f"constexpr int {name}_CAP = {round(cap)};  // height of a capital, px")
        out.append(f"constexpr int {name}_SPACE4 = {round(font.getlength(' ') / SS * 4)};  // width of a space, quarter px")
        out.append(f"static const Glyph {name}_GLYPHS[] = {{")
        for c, w, h, l, t, a, at in rows:
            out.append(f"    {{'{esc(c)}', {w}, {h}, {l}, {t}, {a}, {at}}},")
        out.append("};")
        out.append(f"static const uint8_t {name}_ALPHA[{len(blob)}] = {{")
        for i in range(0, len(blob), 24):
            out.append("    " + ",".join(str(b) for b in blob[i:i + 24]) + ",")
        out.append("};"); out.append("")
    out.append("}  // namespace hound_core")
    open(dst, "w").write("\n".join(out) + "\n")

main(sys.argv[1], sys.argv[2])
