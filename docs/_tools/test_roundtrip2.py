# -*- coding: utf-8 -*-
"""验证新增 EMF 矢量图 / 替换位图 能否正常导出（v2，净化后工作区）。"""
import os, re, shutil, json, sys, io
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', errors='replace')
W = r"F:\Project\VS_Project\SITTool\docs\ppt\w5000_0512"
SVG = os.path.join(W, "authoring-svg-flat"); IMG = os.path.join(W, "images")
M = r"F:\Project\VS_Project\SITTool\docs\_src\plan\media"

shutil.copy(os.path.join(M, "image25.emf"), os.path.join(IMG, "dg_sw_arch.emf"))
shutil.copy(os.path.join(M, "image9.png"),  os.path.join(IMG, "hw_pci2374.png"))

src = open(os.path.join(SVG, "slide_58.svg"), encoding="utf-8").read()
newpic = ('<g id="shape-10" data-pptx-object="picture" data-pptx-frame="95.95 174.55 1089.8 483.59">'
          '<image data-pptx-object="picture" data-pptx-frame="95.95 174.55 1089.8 483.59" '
          'href="../images/dg_sw_arch.emf" x="95.95" y="174.55" width="1089.8" height="483.59" '
          'preserveAspectRatio="xMidYMid meet" /></g>')
out = src.replace("</svg>", newpic + "</svg>").replace("软件设计整体框架", "软件设计整体框架")
open(os.path.join(SVG, "t_emf.svg"), "w", encoding="utf-8").write(out)

out2 = open(os.path.join(SVG, "slide_20.svg"), encoding="utf-8").read().replace(
    "../images/image7.png", "../images/hw_pci2374.png")
open(os.path.join(SVG, "t_png.svg"), "w", encoding="utf-8").write(out2)

json.dump({"schema": "ppt-master.roundtrip-page-plan.v1",
           "pages": [{"source_slide": 58, "svg": "t_emf.svg"},
                     {"source_slide": 20, "svg": "t_png.svg"}]},
          open(os.path.join(W, "page_plan.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
print("ok")
