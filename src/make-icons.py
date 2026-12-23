#!/usr/bin/env python3
"""Шрифт «Redfin Icons» зі значками живлення для панелі.
U+E000..E004 — батарея (рівні 0–4), U+E010..E014 — вона ж із блискавкою, U+E020 — блискавка.
Шрифт, а не зображення: GTK декодує картинки через glycin/bwrap, на телефоні це не працює.
Потрібні Pillow і fonttools:  make-icons.py redfin-icons.ttf"""
from PIL import Image, ImageDraw
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
import sys
S, W, H, U = 8, 30, 16, 8        # пікселів на одиницю, розмір, одиниць шрифту на піксель
BOLT = [(16.6, 0.4), (8.2, 9.0), (13.4, 9.0), (11.4, 15.6), (19.8, 6.8), (14.6, 6.8)]
sc = lambda p: [(x * S, y * S) for x, y in p]

def battery(level, charging):
    im = Image.new("1", (W * S, H * S)); d = ImageDraw.Draw(im)
    d.rounded_rectangle([1 * S, 2 * S, 26 * S, 14 * S], 2.6 * S, outline=1, width=int(1.5 * S))
    d.rounded_rectangle([26.4 * S, 5.6 * S, 28.6 * S, 10.4 * S], 0.9 * S, fill=1)
    d.rectangle([3.5 * S, 4.5 * S, (3.5 + max(level / 4, 0.1) * 20) * S, 11.5 * S], fill=1)
    if charging:                 # проміжок навколо блискавки, щоб читалася на заливці
        d.line(sc(BOLT + BOLT[:2]), fill=0, width=int(3 * S), joint="curve")
        d.polygon(sc(BOLT), fill=1)
    return im

def bolt():
    im = Image.new("1", (W * S, H * S)); ImageDraw.Draw(im).polygon(sc(BOLT), fill=1); return im

def glyph(im):
    pen = TTGlyphPen(None); w, h = im.size; px = im.load(); live = {}
    def box(x0, x1, y0, y1):
        t, b = (h - y0) * U - 160, (h - y1) * U - 160
        pen.moveTo((x0 * U, b)); pen.lineTo((x0 * U, t)); pen.lineTo((x1 * U, t)); pen.lineTo((x1 * U, b)); pen.closePath()
    for y in range(h + 1):       # однакові відрізки сусідніх рядків — один прямокутник
        runs, x = set(), 0
        while y < h and x < w:
            if px[x, y]:
                s = x
                while x < w and px[x, y]: x += 1
                runs.add((s, x))
            else: x += 1
        for r in [r for r in live if r not in runs]: box(*r, live.pop(r), y)
        for r in runs: live.setdefault(r, y)
    return pen.glyph()

icons = {0xE000 + i: battery(i, False) for i in range(5)}
icons |= {0xE010 + i: battery(i, True) for i in range(5)}
icons[0xE020] = bolt()
names = {c: f"uni{c:04X}" for c in icons}
fb = FontBuilder(1024, isTTF=True)
fb.setupGlyphOrder([".notdef"] + list(names.values())); fb.setupCharacterMap(names)
fb.setupGlyf({".notdef": TTGlyphPen(None).glyph(), **{names[c]: glyph(i) for c, i in icons.items()}})
fb.setupHorizontalMetrics({n: (W * S * U, 0) for n in [".notdef"] + list(names.values())})
fb.setupHorizontalHeader(ascent=864, descent=-160)
fb.setupNameTable({"familyName": "Redfin Icons", "styleName": "Regular"})
fb.setupOS2(sTypoAscender=864, sTypoDescender=-160, usWinAscent=864, usWinDescent=160)
fb.setupPost(); fb.save(sys.argv[1])
