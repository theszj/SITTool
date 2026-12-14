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
rels = doc.part.rels

def rid_name(rid):
    try:
        return os.path.basename(rels[rid].target_ref)
    except Exception:
        return "?" + rid

def imgs_in(xml):
    ids = re.findall(r'r:(?:embed|id|link)="([^"]+)"', xml)
    return [i for i in ids if 'image' in (rels[i].target_ref.lower() if i in rels else '')]

lines = []
idx = 0
pending_caption = None
for child in doc.element.body.iterchildren():
    if child.tag == qn('w:p'):
        p = Paragraph(child, doc)
        style = p.style.name
        xml = child.xml
        found = imgs_in(xml)
        if p.text.strip() or (style.startswith('Heading')):
            lines.append("[%s] %s" % (style, p.text.strip()))
        for rid in found:
            idx += 1
            lines.append("      >>> IMG#%d = %s" % (idx, rid_name(rid)))
    elif child.tag == qn('w:tbl'):
        t = Table(child, doc)
        lines.append("[TABLE %dx%d]" % (len(t.rows), len(t.columns)))
        for r in t.rows:
            lines.append("    | " + " | ".join(c.text.replace("\n", "/").strip() for c in r.cells))

with open(os.path.join(outdir, "outline2.txt"), "w", encoding="utf-8") as f:
    f.write("\n".join(lines))
print("total images referenced:", idx)
