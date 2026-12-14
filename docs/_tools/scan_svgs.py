# -*- coding: utf-8 -*-
import os, re, sys, io, json
root = sys.argv[1]
out  = sys.argv[2]
svgs = sorted([f for f in os.listdir(root) if re.match(r'slide_\d+\.svg$', f)])
L = []
for f in svgs:
    t = open(os.path.join(root, f), encoding='utf-8').read()
    L.append("=" * 78)
    L.append("### %s  bytes=%d" % (f, len(t)))
    # top-level groups
    for m in re.finditer(r'<g id="([^"]+)"([^>]*)>', t):
        gid, attrs = m.group(1), m.group(2)
        a = {}
        for k, v in re.findall(r'(data-pptx-[a-z-]+|id|data-ph-type|data-pptx-source-ref)="([^"]*)"', attrs):
            a[k] = v
        if 'layout-shape' in gid or 'master-shape' in gid:
            continue
        src = a.get('data-pptx-source-ref', '')
        kind = a.get('data-pptx-object', '?')
        frame = a.get('data-pptx-frame', '')
        if src.startswith('master:') or src.startswith('layout:'):
            continue
        L.append("  <g %s> kind=%s frame=%s" % (gid, kind, frame))
    for m in re.finditer(r'<image[^>]*href="([^"]+)"[^>]*x="([-\d.]+)" y="([-\d.]+)" width="([-\d.]+)" height="([-\d.]+)"', t):
        L.append("     IMG %s  @%s,%s %sx%s" % (m.group(1), m.group(2), m.group(3), m.group(4), m.group(5)))
    for m in re.finditer(r'<text[^>]*>(.*?)</text>', t, re.S):
        body = m.group(1)
        body = re.sub(r'<[^>]+>', '', body)
        body = body.replace('&amp;', '&').replace('&lt;', '<').replace('&gt;', '>').replace('&quot;', '"')
        idx = t.rfind('<text', 0, m.start())
        # find owning group id
        owner = ''
        for g in re.finditer(r'<g id="([^"]+)"', t[:m.start()]):
            owner = g.group(1)
        if body.strip():
            L.append("     TXT[%s] %s" % (owner, body.strip()[:160]))
    tbl = len(re.findall(r'data-pptx-native-authority', t))
    if tbl:
        L.append("     (native-authority markers: %d)" % tbl)
open(out, 'w', encoding='utf-8').write("\n".join(L))
print("pages:", len(svgs), "lines:", len(L))
