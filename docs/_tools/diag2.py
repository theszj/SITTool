# -*- coding: utf-8 -*-
import re, os, sys, io
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', errors='replace')
sys.path.insert(0, r"C:\Users\pl\.workbuddy\skills\ppt-master\scripts")
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from text_measure import wrap_text, measure_text
import wdeck_engine as E

SVG = E.SVG_DIR
print("### 语义对象组结构对比 (p07 通过 / p08 失败)")
for page, gid in [("p07_tech_hw.svg", "shape-48"), ("p08_tech_sw.svg", "shape-48"),
                  ("p04_overview.svg", "shape-20")]:
    t = open(os.path.join(SVG, page), encoding='utf-8').read()
    m = re.search(r'<g\s+id="%s"[^>]*>' % gid, t)
    print(" ", page, "->", m.group(0))
    b = E.find_g_block(t, gid)
    print("     texts:", len(re.findall(r"<text\b", t[b[1]:b[2]])))

print()
print("### p32 折行结果")
t = open(os.path.join(SVG, "p32_dio_ctrl.svg"), encoding='utf-8').read()
b = E.find_g_block(t, "shape-3")
for mm in re.finditer(r'<text[^>]*y="([\d.]+)"[^>]*>(.*?)</text>', t[b[1]:b[2]], re.S):
    body = re.sub(r'<[^>]+>', '', mm.group(2))
    print("   y=%-8s w=%-8.1f  %s" % (mm.group(1), measure_text(body, size=24, family='宋体'), body))

print()
print("### 尝试对不同 max_width 折行 p32 第 5 段")
s = "u  每个CPU使用5路离散量：GSE、DIF_RESET、DIF_ATT、DIF_FAIL_RESET、DIF_FLASH_WR_EN；"
for mw in (593.4, 560):
    ls, ws, ov = wrap_text(s, size=24, max_width=mw, family='宋体')
    print("  max_width=%.1f ->" % mw)
    for l, w in zip(ls, ws):
        print("     %8.1f  %s" % (w, l))
    print("     oversized:", ov)

print()
print("### p09 第 1 段")
s2 = "u  被测对象为4台飞控计算机——FCC1、FCC2、FCC3和BFCC，每台各使用4路RS422、5路离散量和4路以太网；"
ls, ws, ov = wrap_text(s2, size=24, max_width=1083.45, family='宋体')
for l, w in zip(ls, ws):
    print("     %8.1f (chk %8.1f)  %s" % (w, measure_text(l, size=24, family='宋体'), l))
