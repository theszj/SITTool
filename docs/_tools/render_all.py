# -*- coding: utf-8 -*-
"""渲染全部输出页并合成总览图（EMF 用对应 PNG 替代以显示预览）。"""
import os, sys, io, re, json, base64, mimetypes
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', errors='replace')
import pymupdf as fitz
from PIL import Image

W = r"F:\Project\VS_Project\SITTool\docs\ppt\w5000_0512"
SVG = os.path.join(W, "authoring-svg-flat")
IMG = os.path.join(W, "images")
PNGDIR = r"F:\Project\VS_Project\SITTool\docs\_src\plan\png"
TMP = os.path.join(W, "..", "_preview", "_inline")
OUT = os.path.join(W, "..", "_preview")
os.makedirs(TMP, exist_ok=True); os.makedirs(OUT, exist_ok=True)

EMF2PNG = {"sw_arch.emf": "image25.png", "dg_user.emf": "image28.png",
           "dg_sync.emf": "image46.emf", "dg_card.emf": "image69.emf",
           "dg_health.emf": "image75.emf", "dg_elf.emf": "image85.emf",
           "dg_xml.emf": "image89.emf", "dg_log.emf": "image92.emf"}

def rep(m):
    name = os.path.basename(m.group(1))
    p = os.path.join(IMG, name)
    if name in EMF2PNG:
        cand = os.path.join(PNGDIR, EMF2PNG[name].replace('.emf', '.png'))
        if os.path.exists(cand):
            p = cand
    if not os.path.exists(p):
        return m.group(0)
    mt = mimetypes.guess_type(p)[0] or 'image/png'
    with open(p, 'rb') as fh:
        return 'href="data:%s;base64,%s"' % (mt, base64.b64encode(fh.read()).decode())

pages = [p["svg"] for p in json.load(open(os.path.join(W, "page_plan.json"), encoding='utf-8'))["pages"]]
thumbs = []
for i, f in enumerate(pages, 1):
    t = re.sub(r'href="\.\./images/([^"]+)"', rep, open(os.path.join(SVG, f), encoding='utf-8').read())
    tmp = os.path.join(TMP, f)
    open(tmp, 'w', encoding='utf-8').write(t)
    doc = fitz.open(tmp); pix = doc[0].get_pixmap(matrix=fitz.Matrix(1.4, 1.4))
    out = os.path.join(OUT, "%02d_%s.png" % (i, f[:-4]))
    pix.save(out); doc.close()
    thumbs.append(out)
print("rendered", len(thumbs))

cols, tw = 5, 320
rows = (len(thumbs) + cols - 1) // cols
th = int(tw * 720 / 1280)
sheet = Image.new("RGB", (cols * (tw + 8) + 8, rows * (th + 8) + 8), "white")
for i, p in enumerate(thumbs):
    im = Image.open(p).convert("RGB").resize((tw, th))
    sheet.paste(im, (8 + (i % cols) * (tw + 8), 8 + (i // cols) * (th + 8)))
sheet.save(os.path.join(OUT, "overview.png"))
print("overview", sheet.size)
