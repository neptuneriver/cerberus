#!/usr/bin/env python3
"""I run this only when I change the font or letter size.

    pip install pillow fonttools brotli
    python3 tools/bake_glyphs.py Cinzel.woff2 components/cerberus/glyphs.h

The board can draw the letters straight from the tables in glyphs.h. It doesn't
need the font file or any of these Python packages.
"""

import io
import sys
from pathlib import Path

from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFont

CHARS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,!?'-:&/%"
SIZES = [("BIG", 21), ("SMALL", 16)]
SCALE = 8  # I draw each letter larger first so the edges stay smooth when I shrink it.


def load(path):
    """Convert the compressed font into a form Pillow can read."""
    data = io.BytesIO()
    with TTFont(path) as font:
        font.flavor = None
        font.save(data)
    return data.getvalue()


def draw_letter(font, char):
    # Round outward and leave one extra pixel on each edge.
    left, top, right, bottom = font.getbbox(char, anchor="ls")
    x = left // SCALE - 1
    y = top // SCALE - 1
    width = (right + SCALE - 1) // SCALE + 1 - x
    height = (bottom + SCALE - 1) // SCALE + 1 - y

    image = Image.new("L", (width * SCALE, height * SCALE), 0)
    ImageDraw.Draw(image).text((-x * SCALE, -y * SCALE), char, fill=255, font=font, anchor="ls")
    return image.resize((width, height), Image.BOX), x, y


def glyph_table(data, name, size):
    font = ImageFont.truetype(io.BytesIO(data), size * SCALE)

    # Quarter pixels keep the spacing accurate across a whole line of text.
    def advance(char):
        return round(font.getlength(char) / SCALE * 4)

    cap_height = round(-font.getbbox("H", anchor="ls")[1] / SCALE)
    yield f"constexpr int {name}_CAP = {cap_height};  // height of a capital, px"
    yield f"constexpr int {name}_SPACE4 = {advance(' ')};  // width of a space, quarter px"
    yield f"static const Glyph {name}_GLYPHS[] = {{"
    pixels = bytearray()
    for char in CHARS:
        image, x, y = draw_letter(font, char)
        literal = "\\'" if char == "'" else char
        # The last number points to this letter's first byte in the pixel table.
        yield f"    {{'{literal}', {image.width}, {image.height}, {x}, {y}, {advance(char)}, {len(pixels)}}},"
        pixels.extend(image.tobytes())
    yield "};"

    yield f"static const uint8_t {name}_ALPHA[{len(pixels)}] = {{"
    for start in range(0, len(pixels), 24):
        yield "    " + ",".join(map(str, pixels[start:start + 24])) + ","
    yield "};"
    yield ""


def main(src, dst):
    data = load(src)
    lines = [
        "// Made by tools/bake_glyphs.py from Cinzel (SIL Open Font License 1.1).",
        "// Copyright 2020 The Cinzel Project Authors (https://github.com/NDISCOVER/Cinzel)",
        "#pragma once",
        "#include <cstdint>",
        "",
        "namespace hound_core {",
        "",
        "struct Glyph { char c; uint8_t w, h; int8_t left, top; uint8_t adv4; uint16_t at; };",
        "",
    ]
    for name, size in SIZES:
        lines.extend(glyph_table(data, name, size))
    lines.append("}  // namespace hound_core")
    Path(dst).write_text("\n".join(lines) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
