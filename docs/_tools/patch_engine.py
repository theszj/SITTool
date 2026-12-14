# -*- coding: utf-8 -*-
import io, sys, py_compile
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', errors='replace')
p = r"F:\Project\VS_Project\SITTool\docs\_tools\wdeck_engine.py"
t = open(p, encoding='utf-8').read()

OLD_A = 'SVG_DIR = os.path.join(W, "authoring-svg-flat")'
NEW_A = ('SVG_DIR = os.path.join(W, "authoring-svg-flat")\n'
         'SRC_SVG_DIR = r"F:\\Project\\VS_Project\\SITTool\\docs\\ppt\\_skeleton\\authoring-svg-flat"')
if "SRC_SVG_DIR" not in t:
    t = t.replace(OLD_A, NEW_A)

OLD_B = ('svg = read(os.path.join(SVG_DIR, p.get("src") or ("slide_%02d.svg" % p["slide"])))')
NEW_B = ('src_name = p.get("src") or ("slide_%02d.svg" % p["slide"])\n'
         '    svg = read(os.path.join(SRC_SVG_DIR, src_name))')
if "SRC_SVG_DIR, src_name" not in t:
    t = t.replace(OLD_B, NEW_B)

open(p, "w", encoding="utf-8").write(t)
py_compile.compile(p, doraise=True)
print("patched ok; SRC_SVG_DIR present:", "SRC_SVG_DIR, src_name" in open(p, encoding='utf-8').read())
