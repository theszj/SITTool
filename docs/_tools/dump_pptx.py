# -*- coding: utf-8 -*-
import sys, os, io, json
from pptx import Presentation
from pptx.util import Emu

sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', errors='replace')

path = sys.argv[1]
prs = Presentation(path)
W = prs.slide_width; H = prs.slide_height
print("SLIDE_SIZE %s x %s in  (%sx%s)  ratio=%.4f" % (W/914400, H/914400, W, H, W/H))
print("SLIDES %d" % len(prs.slides))
print("LAYOUTS: " + ", ".join("%s|%s" % (l.name, l.slide_master.name if l.slide_master else "-") for l in prs.slide_masters[0].slide_layouts))
print()

for i, s in enumerate(prs.slides, 1):
    print("=" * 70)
    print("SLIDE %d  layout=%s" % (i, s.slide_layout.name))
    notes = ""
    try:
        if s.has_notes_slide:
            notes = s.notes_slide.notes_text_frame.text
    except Exception as e:
        notes = "<err %s>" % e
    for sh in s.shapes:
        t = sh.shape_type
        nm = sh.name
        try:
            pos = "L%.2f T%.2f W%.2f H%.2f" % (sh.left/914400, sh.top/914400, sh.width/914400, sh.height/914400)
        except Exception:
            pos = "L? T? W? H?"
        txt = ""
        if sh.has_text_frame:
            txt = " | ".join(p.text for p in sh.text_frame.paragraphs if p.text.strip())
        extra = ""
        if sh.shape_type == 13 or nm.lower().startswith("picture") or nm.lower().startswith("图片"):
            extra = " [PICTURE]"
        if sh.has_table:
            tb = sh.table
            extra += " [TABLE %dx%d]" % (len(tb.rows), len(tb.columns))
            for r in tb.rows:
                extra += "\n        ROW: " + " || ".join(c.text.replace("\n", " / ") for c in r.cells)
        print("  - %-28s %-16s %s%s %s" % (nm[:28], str(t)[:16], pos, extra, ("TEXT=" + txt[:400]) if txt else ""))
        if sh.shape_type == 6:  # group
            try:
                for sub in sh.shapes:
                    stxt = ""
                    if sub.has_text_frame:
                        stxt = " | ".join(p.text for p in sub.text_frame.paragraphs if p.text.strip())
                    print("      * %-24s %s %s" % (sub.name[:24], str(sub.shape_type)[:14], ("TEXT=" + stxt[:300]) if stxt else ""))
            except Exception:
                pass
    if notes:
        print("  NOTES: " + notes.replace("\n", " \\n ")[:3000])
