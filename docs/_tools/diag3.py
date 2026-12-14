# -*- coding: utf-8 -*-
import sys, os, io
from xml.etree import ElementTree as ET
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', errors='replace')
S = r"C:\Users\pl\.workbuddy\skills\ppt-master\scripts"
sys.path.insert(0, S)
from svg_quality.checker import SVGQualityChecker as Q
from svg_to_pptx.drawingml.text_properties import (
    resolve_project_font_sizes, resolve_project_letter_spacings)
from text_measure import measure_text

SVG = r"F:\Project\VS_Project\SITTool\docs\ppt\w5000_0512\authoring-svg-flat"

for page, gid in [("p32_dio_ctrl.svg", "shape-3"), ("p09_interface.svg", "shape-48")]:
    p = os.path.join(SVG, page)
    root = ET.parse(p).getroot()
    parents = {id(c): pt for pt in root.iter() for c in pt}
    fs = resolve_project_font_sizes(root)
    sp = resolve_project_letter_spacings(root, fs)
    print("=" * 70); print(page)
    for g in root.iter():
        if g.get('id') == gid:
            for t in g.iter():
                if t.tag.rsplit('}', 1)[-1] != 'text':
                    continue
                txt = ''.join(t.itertext())
                if not txt.strip():
                    continue
                bounds = Q._estimated_text_bounds(t, parents, fs, sp, include_headroom=True)
                w = bounds[2] - bounds[0] if bounds else -1
                mine = measure_text(txt, size=fs.get(id(t), 0), family='宋体')
                print("  size=%-5s spacing=%-6s mine=%7.1f chk=%7.1f ratio=%.3f  %s"
                      % (fs.get(id(t)), sp.get(id(t)), mine, w, (w / mine if mine else 0), txt[:48]))
