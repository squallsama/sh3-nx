#!/usr/bin/env python3
"""launcher_font_cyrillic.py FONT.ttf: adds the Cyrillic letters to assets/font.bmp, the launcher's glyph atlas
(src/d3d8/launcher.c, next_glyph): А-я in cells 96-159 and Ё, ё in 160-161 of a 16-column grid of 40x80 cells,
baseline at 60, gray = coverage, below the ASCII rows that tools/launcher_assets.py draws. The letters are sized to
the atlas' capital height and drawn 4 times bigger with a 2-pixel outline, then shrunk, close to the ASCII glyphs'
weight. The atlas in the repository uses DejaVu Sans Mono. Needs Pillow."""
import sys
from PIL import Image, ImageDraw, ImageFont

src = Image.open('assets/font.bmp').convert('L').crop((0, 0, 640, 480))  # the ASCII rows

def ink(im):
    return im.point(lambda v: 255 if v > 100 else 0).getbbox()

def render(path, size, ch):
    f = ImageFont.truetype(path, size * 4)
    im = Image.new('L', (160, 320), 0)
    d = ImageDraw.Draw(im)
    d.text(((160 - d.textlength(ch, font=f)) / 2, 240), ch, font=f, fill=255, anchor='ls', stroke_width=2, stroke_fill=255)
    return im.resize((40, 80), Image.LANCZOS)

cap = ink(src.crop((33 * 40 % 640, 33 // 16 * 80, 33 * 40 % 640 + 40, 33 // 16 * 80 + 80)))  # 'A'
height = cap[3] - cap[1]
size = min(range(30, 90), key=lambda s: abs((lambda b: b[3] - b[1])(ink(render(sys.argv[1], s, '\u0410'))) - height))
out = Image.new('L', (640, 880), 0)
out.paste(src, (0, 0))
for i, ch in enumerate([chr(c) for c in range(0x410, 0x450)] + ['\u0401', '\u0451']):
    cell = 96 + i
    out.paste(render(sys.argv[1], size, ch), (cell % 16 * 40, cell // 16 * 80))
pal = []
for v in range(256): pal += [v, v, v]
atlas = Image.frombytes('P', out.size, out.tobytes())
atlas.putpalette(pal)
atlas.save('assets/font.bmp')
print('Cyrillic at size', size)
