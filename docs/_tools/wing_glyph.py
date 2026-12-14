# -*- coding: utf-8 -*-
"""从 Wingdings 取指定位形的轮廓，画成 SVG 再渲成 PNG，用于确认实际字形。"""
import io, os, sys
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', errors='replace')
from fontTools.ttLib import TTFont
from fontTools.pens.svgPathPen import SVGPathPen
import pymupdf as fitz

f = TTFont(r'C:\Windows\Fonts\wingding.ttf')
cmap = {}
for t in f['cmap'].tables:
    cmap.update(t.cmap)
gs = f.getGlyphSet()
upm = f['head'].unitsPerEm

items = [('l', 0x6C), ('m', 0x6D), ('n', 0x6E), ('o', 0x6F),
         ('u', 0x75), ('v', 0x76), ('q', 0x71), ('D8', 0xD8)]

cell = 90
parts = []
for i, (name, cp) in enumerate(items):
    gname = cmap.get(cp)
    x = i * cell + 18
    parts.append('<text x="%d" y="%d" font-size="12" fill="#888">%s</text>'
                 % (i * cell + 14, 84, name + '/0x%02X' % cp))
    if not gname:
        continue
    pen = SVGPathPen(gs)
    try:
        gs[gname].draw(pen)
    except Exception as e:
        print('draw fail', name, e); continue
    d = pen.getCommands()
    scale = 46.0 / upm
    parts.append('<g transform="translate(%d,26) scale(%.5f,-%.5f)">'
                 '<path d="%s" fill="#000"/></g>' % (x, scale, scale, d))

svg = ('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="110" viewBox="0 0 %d 110">'
       '<rect width="100%%" height="100%%" fill="#fff"/>%s</svg>'
       % (len(items) * cell, len(items) * cell, "".join(parts)))
tmp = r'F:\Project\VS_Project\SITTool\docs\ppt\_preview\_wg.svg'
open(tmp, 'w', encoding='utf-8').write(svg)
doc = fitz.open(tmp)
pix = doc[0].get_pixmap(matrix=fitz.Matrix(1.2, 1.2))
pix.save(r'F:\Project\VS_Project\SITTool\docs\ppt\_preview\_wingdings.png')
print('rendered', pix.width, pix.height)
