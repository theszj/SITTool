# -*- coding: utf-8 -*-
import sys, os, io, zipfile, shutil
from docx import Document

outdir = sys.argv[2]
os.makedirs(outdir, exist_ok=True)
doc = Document(sys.argv[1])
lines = []

def iter_block_items(parent):
    from docx.oxml.ns import qn
    from docx.table import Table
    from docx.text.paragraph import Paragraph
    body = parent.element.body
    for child in body.iterchildren():
        if child.tag == qn('w:p'):
            yield Paragraph(child, parent)
        elif child.tag == qn('w:tbl'):
            yield Table(child, parent)

from docx.table import Table
from docx.text.paragraph import Paragraph
n_pic = 0
for block in iter_block_items(doc):
    if isinstance(block, Paragraph):
        t = block.text.strip()
        has_img = 'graphicData' in block._p.xml
        if has_img:
            n_pic += 1
        if t or has_img:
            tag = "[%s]" % block.style.name
            if has_img:
                tag += " [IMAGE]"
            lines.append("%s %s" % (tag, t))
    elif isinstance(block, Table):
        lines.append("[TABLE %dx%d]" % (len(block.rows), len(block.columns)))
        for r in block.rows[:40]:
            lines.append("    | " + " | ".join(c.text.replace("\n", " / ").strip() for c in r.cells))

txt = "\n".join(lines)
with open(os.path.join(outdir, "text.txt"), "w", encoding="utf-8") as f:
    f.write(txt)
print("paragraph-ish lines:", len(lines), "inline images:", n_pic)

# extract media
media_dir = os.path.join(outdir, "media")
os.makedirs(media_dir, exist_ok=True)
z = zipfile.ZipFile(sys.argv[1])
names = [n for n in z.namelist() if n.startswith("word/media/")]
for n in names:
    with open(os.path.join(media_dir, os.path.basename(n)), "wb") as f:
        f.write(z.read(n))
print("media files:", len(names))
for n in names:
    print("  ", n, z.getinfo(n).file_size)
