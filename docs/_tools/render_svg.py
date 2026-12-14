# -*- coding: utf-8 -*-
"""内联图片后渲染 SVG 为 PNG，用于目视检查版面（含图片位置）。"""
import os, sys, io, re, base64, mimetypes
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', errors='replace')
import pymupdf as fitz

W = r"F:\Project\VS_Project\SITTool\docs\ppt\w5000_0512"
SVG = os.path.join(W, "authoring-svg-flat")
IMG = os.path.join(W, "images")
TMP = r"F:\Project\VS_Project\SITTool\docs\ppt\_preview\_inline"
OUT = r"F:\Project\VS_Project\SITTool\docs\ppt\_preview"
os.makedirs(TMP, exist_ok=True); os.makedirs(OUT, exist_ok=True)

def inline(text):
    def rep(m):
        p = os.path.join(IMG, os.path.basename(m.group(1)))
        if not os.path.exists(p):
            return m.group(0)
        mt = mimetypes.guess_type(p)[0] or 'application/octet-stream'
        with open(p, 'rb') as fh:
            b64 = base64.b64encode(fh.read()).decode()
        return 'href="data:%s;base64,%s"' % (mt, b64)
    return re.sub(r'href="\.\./images/([^"]+)"', rep, text)

for f in sys.argv[1:]:
    t = inline(open(os.path.join(SVG, f), encoding='utf-8').read())
    tmp = os.path.join(TMP, f)
    open(tmp, 'w', encoding='utf-8').write(t)
    try:
        doc = fitz.open(tmp); page = doc[0]
        pix = page.get_pixmap(matrix=fitz.Matrix(1.0, 1.0))
        pix.save(os.path.join(OUT, f[:-4] + ".png"))
        print("rendered", f, pix.width, "x", pix.height)
        doc.close()
    except Exception as e:
        print("FAIL", f, e)
