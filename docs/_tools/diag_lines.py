# -*- coding: utf-8 -*-
import re, os, sys, io
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', errors='replace')
SVG = r"F:\Project\VS_Project\SITTool\docs\ppt\w5000_0512\authoring-svg-flat"

def cjk(s):
    return sum(1.0 if ord(c) > 0x2E80 else 0.55 for c in s)

for page, gid in [("p13_dio.svg", "shape-3"), ("p08_tech_sw.svg", "shape-48"),
                  ("p07_tech_hw.svg", "shape-48"), ("p11_hw_compose.svg", "shape-13")]:
    t = open(os.path.join(SVG, page), encoding='utf-8').read()
    m = re.search(r'<g\s+id="%s"[^>]*data-pptx-frame="([^"]*)"' % gid, t)
    frame = m.group(1) if m else "?"
    print("=" * 70)
    print(page, "frame:", frame)
    # 取该组内的 text
    a = t.index('<g id="%s"' % gid)
    b = t.index('</g>', a)
    for mm in re.finditer(r'<text[^>]*y="([\d.]+)"[^>]*font-size="([\d.]+)"[^>]*>(.*?)</text>', t[a:b], re.S):
        body = re.sub(r'<[^>]+>', '', mm.group(3))
        n = len(body)
        print("  y=%-8s size=%-5s len=%-3d cjk=%-6.1f  %s" % (mm.group(1), mm.group(2), n, cjk(body), body))
