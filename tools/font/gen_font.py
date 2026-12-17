#!/usr/bin/env python3
"""Gera src/play/font_data.hpp: fonte bitmap 1 bit (ASCII e Latin-1, o que
cobre o portugues) rasterizada da DejaVu Sans Bold.

A fonte gerada se chama "fonte retrox" e e derivada da DejaVu Sans: a licenca
Bitstream Vera (third_party/retrox_font/LICENSE) permite modificar e
redistribuir desde que o nome nao contenha "Bitstream" nem "Vera".

Uso: python3 tools/font/gen_font.py [/caminho/DejaVuSans-Bold.ttf]
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

TTF = sys.argv[1] if len(sys.argv) > 1 else "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
SIZE = 15
THRESHOLD = 110
CODEPOINTS = list(range(32, 127)) + list(range(160, 256))

font = ImageFont.truetype(TTF, SIZE)
ascent, descent = font.getmetrics()
height = ascent + descent
glyphs = []
for cp in CODEPOINTS:
    ch = chr(cp)
    advance = round(font.getlength(ch)) if hasattr(font, "getlength") else font.getsize(ch)[0]
    img = Image.new("L", (40, height), 0)
    ImageDraw.Draw(img).text((4, 0), ch, font=font, fill=255)
    bbox = img.point(lambda v: 255 if v >= THRESHOLD else 0).getbbox()
    if bbox is None:
        glyphs.append((cp, 0, advance, 0, [0] * height))
        continue
    x0, x1 = bbox[0], bbox[2]
    width = x1 - x0
    assert width <= 32, (cp, width)
    rows = []
    for y in range(height):
        bits = 0
        for x in range(width):
            if img.getpixel((x0 + x, y)) >= THRESHOLD:
                bits |= 1 << x
        rows.append(bits)
    glyphs.append((cp, width, advance, x0 - 4, rows))

out = Path(__file__).resolve().parents[2] / "src/play/font_data.hpp"
lines = [
    "#pragma once",
    "// GERADO por tools/font/gen_font.py: nao editar a mao.",
    "// Fonte retrox: bitmap 1 bit derivado da DejaVu Sans Bold (licenca em",
    "// third_party/retrox_font/LICENSE).",
    "#include <cstdint>",
    "",
    "namespace retrox::play::font {",
    "",
    f"constexpr int kHeight = {height};",
    f"constexpr int kAscent = {ascent};",
    "",
    "struct Glyph {",
    "    uint16_t codepoint;",
    "    uint8_t width;    // largura do bitmap",
    "    uint8_t advance;  // avanco da caneta",
    "    int8_t left;      // deslocamento do bitmap em relacao a caneta",
    "    uint32_t rows[kHeight];  // bit x = coluna x",
    "};",
    "",
    "inline constexpr Glyph kGlyphs[] = {",
]
for cp, width, advance, left, rows in glyphs:
    lines.append(f"    {{{cp}, {width}, {advance}, {left}, {{{', '.join(hex(r) for r in rows)}}}}},")
lines += ["};", "", "} // namespace retrox::play::font", ""]
out.write_text("\n".join(lines), encoding="utf-8")
print(f"{len(glyphs)} glifos, altura {height}: {out}")
