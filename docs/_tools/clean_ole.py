# -*- coding: utf-8 -*-
"""净化模板源文件 v2：只移除指向 ppt/embeddings/ 的关系与 part，不触碰其它 rId。"""
import zipfile, re, sys, io
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', errors='replace')

SRC = r"F:\Project\VS_Project\CPAETest\other\文档\方案评审\滑行避撞感知设备测试验证设备-设计方案评审-20240712.pptx"
DST = r"F:\Project\VS_Project\SITTool\docs\_src\source_clean.pptx"

zin = zipfile.ZipFile(SRC)
names = zin.namelist()
report = []

def strip_ole(text):
    out, i = [], 0
    while True:
        a = text.find('<p:graphicFrame', i)
        if a < 0:
            out.append(text[i:]); break
        b = text.find('</p:graphicFrame>', a)
        if b < 0:
            out.append(text[i:]); break
        b += len('</p:graphicFrame>')
        blk = text[a:b]
        if 'oleObj' in blk:
            out.append(text[i:a])
        else:
            out.append(text[i:b])
        i = b
    return ''.join(out)

zout = zipfile.ZipFile(DST, 'w', zipfile.ZIP_DEFLATED)
for n in names:
    if n.startswith('ppt/embeddings/'):
        report.append("DROP %s" % n); continue
    data = zin.read(n)
    if n.endswith('.rels'):
        t = data.decode('utf-8')
        t2 = re.sub(r'<Relationship[^>]*Target="[^"]*embeddings/[^"]*"[^>]*/>', '', t)
        if t2 != t:
            report.append("REL-EMBED %s" % n)
            data = t2.encode('utf-8')
    elif re.match(r'ppt/slides/slide\d+\.xml$', n):
        t = data.decode('utf-8')
        t2 = strip_ole(t)
        if t2 != t:
            report.append("STRIP-OLE %s" % n)
            data = t2.encode('utf-8')
    elif n == '[Content_Types].xml':
        t = data.decode('utf-8')
        t2 = re.sub(r'<Override[^>]*PartName="/ppt/embeddings/[^"]*"[^>]*/>', '', t)
        t2 = re.sub(r'<Default[^>]*Extension="(vsdx|vsd|bin)"[^>]*/>', '', t2)
        if t2 != t:
            report.append("CTYPES cleaned")
            data = t2.encode('utf-8')
    zout.writestr(n, data)
zout.close()
open(r"F:\Project\VS_Project\SITTool\docs\_src\clean_report.txt", 'w', encoding='utf-8').write("\n".join(report))
print("done. changed entries:", len(report))
