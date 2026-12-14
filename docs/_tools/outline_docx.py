# -*- coding: utf-8 -*-
import sys, os, zipfile, re
from docx import Document
from docx.oxml.ns import qn
from docx.table import Table
from docx.text.paragraph import Paragraph

src = sys.argv[1]
outdir = sys.argv[2]
os.makedirs(outdir, exist_ok=True)

doc = Document(src)
z = zipfile.ZipFile(src)
rels = doc.part.rels

def rid_to_name(rid):
    try:
        r = rels[rid]
        return os.path.basename(r.target_ref)
    except Exception:
        return "?"

def iter_blocks(parent):
    for child in parent.element.body.iterchildren():
        if child.tag == qn('w:p'):
            yield Paragraph(child, parent)
        elif child.tag == qn('w:tbl'):
            yield Table(child, parent)

lines = []
idx = 0
for b in iter_blocks(doc):
    if isinstance(b, Paragraph):
        style = b.style.name
        xml = b._p.xml
        imgs = re.findall(r'r:embed="([^"]+)"', xml)
        if style.startswith('Heading') or style in ('Title', 'Subtitle'):
            lines.append("\n### [%s] %s" % (style, b.text.strip()))
        elif b.text.strip():
            lines.append("[%s] %s" % (style, b.text.strip()))
        for rid in imgs:
            idx += 1
            lines.append(">>> IMG#%d  %s" % (idx, rid_to_name(rid)))
    else:
        first = " | ".join(c.text.replace("\n", "/").strip() for c in b.rows[0].cells)
        lines.append("[TABLE %dx%d] %s" % (len(b.rows), len(b.columns), first[:200]))

with open(os.path.join(outdir, "outline.txt"), "w", encoding="utf-8") as f:
    f.write("\n".join(lines))
print("images:", idx)
