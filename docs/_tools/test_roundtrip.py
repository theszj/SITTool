# -*- coding: utf-8 -*-
"""小规模验证：新增 EMF 矢量图 + 替换图片，确认往返导出路径可用。"""
import os, re, shutil, json, sys, io
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', errors='replace')

W = r"F:\Project\VS_Project\SITTool\docs\ppt\w5000_20260920"
SVG = os.path.join(W, "authoring-svg-flat")
IMG = os.path.join(W, "images")
PLAN_MEDIA = r"F:\Project\VS_Project\SITTool\docs\_src\plan\media"

# 1) 放入素材
shutil.copy(os.path.join(PLAN_MEDIA, "image25.emf"), os.path.join(IMG, "dg_sw_arch.emf"))
shutil.copy(os.path.join(PLAN_MEDIA, "image9.png"),  os.path.join(IMG, "hw_pci2374.png"))
print("assets copied")

# 2) t_emf.svg —— 以 slide_58 为骨架，删除 OLE 代理，插入软件总体框图 EMF
src = open(os.path.join(SVG, "slide_58.svg"), encoding="utf-8").read()
out = re.sub(r'<image id="shape-10".*?/>', '', src, flags=re.S)
assert 'source-proxy' not in out, "proxy not removed"
newpic = ('<g id="shape-10" data-pptx-object="picture" data-pptx-frame="95.95 174.55 1089.8 483.59">\n'
          '<image data-pptx-object="picture" data-pptx-frame="95.95 174.55 1089.8 483.59" '
          'href="../images/dg_sw_arch.emf" x="95.95" y="174.55" width="1089.8" height="483.59" '
          'preserveAspectRatio="xMidYMid meet" />\n</g>')
out = out.replace('</svg>', newpic + '</svg>')
out = out.replace('软件设计整体框架', '软件设计整体框架（验证）')
open(os.path.join(SVG, "t_emf.svg"), "w", encoding="utf-8").write(out)

# 3) t_png.svg —— 以 slide_20 为骨架，把右侧图片换成硬件照片
src = open(os.path.join(SVG, "slide_20.svg"), encoding="utf-8").read()
out = src.replace('../images/image7.png', '../images/hw_pci2374.png')
out = out.replace('铭牌标识丝印', '验证页 PNG')
open(os.path.join(SVG, "t_png.svg"), "w", encoding="utf-8").write(out)

# 4) 临时页面计划
plan = {"schema": "ppt-master.roundtrip-page-plan.v1",
        "pages": [{"source_slide": 58, "svg": "t_emf.svg"},
                  {"source_slide": 20, "svg": "t_png.svg"}]}
open(os.path.join(W, "page_plan.json"), "w", encoding="utf-8").write(json.dumps(plan, ensure_ascii=False, indent=1))
print("test plan written")
