# -*- coding: utf-8 -*-
"""W5000 方案评审 PPT —— 页面生成引擎（v2）。

折行与容量判断复用 ppt-master 自带的文本测量器（与质量校验器同一模型），
按“最大可用宽度”折行；若行数超出页面高度，自动逐级缩小字号直至适配。

在往返工作区的原生页面上就地改写：标题 / 栏目标签 / 正文 / 正文框几何 / 图片，
其余 data-pptx-* 属性一律保留。未编辑页保持原生直通。
"""
import os, re, shutil, json, sys, io

SKILL_SCRIPTS = r"C:\Users\pl\.workbuddy\skills\ppt-master\scripts"
if SKILL_SCRIPTS not in sys.path:
    sys.path.insert(0, SKILL_SCRIPTS)
from text_measure import wrap_text, measure_text  # noqa: E402

W = r"F:\Project\VS_Project\SITTool\docs\ppt\w5000_0512"
SVG_DIR = os.path.join(W, "authoring-svg-flat")
SRC_SVG_DIR = r"F:\Project\VS_Project\SITTool\docs\ppt\_skeleton\authoring-svg-flat"
IMG_DIR = os.path.join(W, "images")
NOTES_DIR = os.path.join(W, "notes")
MEDIA = r"F:\Project\VS_Project\SITTool\docs\_src\plan\media"
Y_LIMIT = 700.0          # 正文末行最大基线
REPORT = []

# ---------------------------------------------------------------- SVG 基础

def read(p):
    with open(p, encoding="utf-8") as f:
        return f.read()

def write(p, t):
    with open(p, "w", encoding="utf-8") as f:
        f.write(t)

def find_g_block(svg, gid):
    m = re.search(r'<g\s+id="%s"' % re.escape(gid), svg)
    if not m:
        return None
    inner_start = svg.index(">", m.end()) + 1
    i, depth = inner_start, 1
    while depth:
        ng, nc = svg.find("<g", i), svg.find("</g>", i)
        if nc < 0:
            return None
        if 0 <= ng < nc:
            depth += 1; i = ng + 2
        else:
            depth -= 1; i = nc + 4
    return (m.start(), inner_start, nc, i)

def frame_of(svg, gid):
    m = re.search(r'<g\s+id="%s"[^>]*data-pptx-frame="([^"]*)"' % re.escape(gid), svg)
    if not m:
        return None
    return [float(v) for v in m.group(1).split()]

def group_attrs(svg, gid):
    m = re.search(r'<g\s+id="%s"([^>]*)>' % re.escape(gid), svg)
    return m.group(1) if m else ""

def first_text_meta(svg, gid):
    b = find_g_block(svg, gid)
    inner = svg[b[1]:b[2]]
    m = re.search(r"<text\b[^>]*>.*?</text>", inner, re.S)
    if not m:
        return None
    tag = m.group(0)[:m.group(0).index(">") + 1]
    g = lambda k, d=None: (re.search(r'%s="([^"]*)"' % k, tag).group(1)
                           if re.search(r'%s="([^"]*)"' % k, tag) else d)
    return dict(x=float(g("x", 0)), y=float(g("y", 0)),
                size=float(g("font-size", 24)), fill=g("fill", "#000000"),
                anchor=g("text-anchor", "start"), family=g("font-family"),
                weight=g("font-weight"))

def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")

def fmt(v):
    return "%g" % v

def root_family(svg):
    m = re.search(r"<svg\b[^>]*font-family=\"([^\"]*)\"", svg)
    if not m:
        return "Calibri"
    return m.group(1).replace("&quot;", '"').split(",")[0].strip().strip('"') or "Calibri"

def eff_family(svg, meta):
    """解析文本实际生效的字体族（元素自身 → 根 svg），与校验器一致。"""
    if meta.get("family"):
        return meta["family"].replace("&quot;", '"').split(",")[0].strip().strip('"')
    return root_family(svg)

# ---- 校验器同源：测算文本溢出比例 --------------------------------------

from xml.etree import ElementTree as ET                       # noqa: E402
from svg_quality.checker import SVGQualityChecker as _Q       # noqa: E402
from svg_to_pptx.drawingml.text_properties import (           # noqa: E402
    resolve_project_font_sizes as _rfs,
    resolve_project_letter_spacings as _rls)

def _overflow(svg_text, gid):
    """返回 (groupId 内最大水平溢出比例, 最大竖直溢出比例)。"""
    try:
        root = ET.fromstring(svg_text)
    except Exception:
        return 0.0, 0.0
    parents = {id(c): p for p in root.iter() for c in p}
    fs = _rfs(root)
    sp = _rls(root, fs)
    hmax = vmax = 0.0
    for g in root.iter():
        if g.get("id") != gid:
            continue
        frame = g.get("data-pptx-frame")
        if not frame:
            continue
        fl, ft, fw, fh = [float(v) for v in frame.split()]
        for t in g.iter():
            if t.tag.rsplit('}', 1)[-1] != 'text':
                continue
            if not ''.join(t.itertext()).strip():
                continue
            est = _Q._estimated_text_bounds(t, parents, fs, sp, include_headroom=True)
            if not est:
                continue
            l, tp, r, b = est
            if r > fl + fw:
                hmax = max(hmax, (r - fl - fw) / fw)
            if b > 720.0:
                vmax = max(vmax, (b - 720.0) / 720.0)
    return hmax, vmax

def strip_import_attrs(tag):
    for k in ("data-pptx-text-model", "data-paragraph-line-height", "data-paragraph-line-break"):
        tag = re.sub(r'\s*%s="[^"]*"' % k, "", tag)
    return tag

def _text_el(x, y, size, fill, anchor, body, family=None, weight=None, extra=""):
    fam = ' font-family="%s"' % family if family else ""
    wt = ' font-weight="%s"' % weight if weight else ""
    return ('<text x="%.2f" y="%.2f" text-anchor="%s" xml:space="preserve"%s font-size="%s" fill="%s"%s%s>%s</text>'
            % (x, y, anchor, fam, ("%g" % size), fill, wt, extra, esc(body)))

# ------------------------------------------------------------ 书写接口

def set_title(svg, gid, value, page=""):
    """替换单行标题：按所属框宽自动缩字号。"""
    b = find_g_block(svg, gid)
    inner = svg[b[1]:b[2]]
    m = re.search(r"<text\b[^>]*>.*?</text>", inner, re.S)
    tag = strip_import_attrs(m.group(0)[:m.group(0).index(">") + 1])
    meta = first_text_meta(svg, gid)
    fr = frame_of(svg, gid)
    if fr and meta["anchor"] == "start":
        max_w = fr[0] + fr[2] - meta["x"]
    else:
        max_w = fr[2] if fr else 1000
    size = meta["size"]
    fam0 = eff_family(svg, meta)
    while size > 14 and measure_text(value, size=size, family=fam0, weight=meta["weight"] or "normal") > max_w:
        size -= 1
    if measure_text(value, size=size, family=fam0) > max_w:
        REPORT.append("TITLE-OVER %s %s" % (page, gid))
    new = _text_el(meta["x"], meta["y"], size, meta["fill"], meta["anchor"], value,
                   family=meta["family"], weight=meta["weight"])
    return svg[:b[1]] + inner[:m.start()] + new + inner[m.end():] + svg[b[2]:]

def set_label(svg, gid, value, page="", plain=False):
    """替换栏目标签，保留模板的「符号 tspan + 文字 tspan」结构与配色。

    模板模板符号来自 Wingdings 项目符号（导入时被物化成字符 u/Ø），
    这里换回可取的真实字形：u→◆、Ø→→。plain=True 时整段无符号。
    """
    b = find_g_block(svg, gid)
    inner = svg[b[1]:b[2]]
    m = re.search(r"<text\b[^>]*>.*?</text>", inner, re.S)
    whole = m.group(0)
    open_tag = strip_import_attrs(whole[:whole.index(">") + 1])
    body = whole[whole.index(">") + 1: whole.rindex("</text>")]
    spans = re.findall(r"<tspan\b[^>]*>.*?</tspan>", body, re.S)
    meta = first_text_meta(svg, gid)
    fr = frame_of(svg, gid)
    max_w = (fr[0] + fr[2] - meta["x"]) if fr else 900
    fam0 = eff_family(svg, meta)

    if plain or not spans:
        new_body = esc(value)
        plain_text = value
    else:
        bullet = re.sub(r">\s*[uU\u00d8\u25cf\u25a0\u25c6\u25cb\u25a1]\s*<", ">◆  <", spans[0])
        tail_open = re.match(r"<tspan\b[^>]*>", spans[-1]).group(0)
        new_body = bullet + tail_open + esc(value) + "</tspan>"
        plain_text = re.sub(r"<[^>]+>", "", new_body)

    size = meta["size"]
    while size > 14 and measure_text(plain_text, size=size, family=fam0,
                                     weight=meta["weight"] or "normal") > max_w:
        size -= 1
    if measure_text(plain_text, size=size, family=fam0) > max_w:
        REPORT.append("LABEL-OVER %s %s" % (page, gid))
    new = re.sub(r'font-size="[^"]*"', 'font-size="%s"' % fmt(size), open_tag)
    new = new + new_body + "</text>"
    return svg[:b[1]] + inner[:m.start()] + new + inner[m.end():] + svg[b[2]:]

def set_frame(svg, gid, x, y, w, h):
    b = find_g_block(svg, gid)
    inner = svg[b[1]:b[2]]
    fr = "%.2f %.2f %.2f %.2f" % (x, y, w, h)
    inner = re.sub(r'data-pptx-frame="[^"]*"', 'data-pptx-frame="%s"' % fr, inner)
    inner = re.sub(r'd="M [-\d.]+ [-\d.]+ L [-\d.]+ [-\d.]+ L [-\d.]+ [-\d.]+ L [-\d.]+ [-\d.]+ Z"',
                   'd="M %.2f %.2f L %.2f %.2f L %.2f %.2f L %.2f %.2f Z"' %
                   (x, y, x + w, y, x + w, y + h, x, y + h), inner)
    out = svg[:b[1]] + inner + svg[b[2]:]
    tag = re.search(r'<g\s+id="%s"[^>]*>' % re.escape(gid), out)
    out = out[:tag.start()] + re.sub(r'data-pptx-frame="[^"]*"', 'data-pptx-frame="%s"' % fr, tag.group(0)) + out[tag.end():]
    return out

def set_body(svg, gid, paragraphs, frame=None, page=""):
    """重写正文：用校验器同源测量器折行 + 实测回校，必要时缩字号/收窄行宽。

    带 data-pptx-semantic-object 的载体只能有一个 paragraph-based 文本组件，
    此时所有行合并为一个 <text>，逐行用 <tspan x y> 定位。
    """
    meta = first_text_meta(svg, gid)
    if meta is None:
        raise RuntimeError("no text in " + gid)
    if frame:
        fx, fy, fw, fh = frame
    else:
        fx, fy, fw, fh = frame_of(svg, gid)
    base_w = fx + fw - meta["x"]
    fam0 = eff_family(svg, meta)
    wt = meta["weight"] or "normal"
    single = 'data-pptx-semantic-object' in group_attrs(svg, gid)

    def render(size, max_w):
        lines = []
        for p in paragraphs:
            ls, _, over = wrap_text(p, size=size, max_width=max_w, family=fam0, weight=wt)
            for o in over:
                REPORT.append("UNIT-OVER %s %r" % (page, o[0]))
            lines.extend(ls)
        pitch = max(size * 1.2, 16)
        x, y0 = meta["x"], meta["y"]
        if single:
            first = esc(lines[0]) if lines else ""
            rest = "".join('<tspan x="%.2f" dy="%.2f">%s</tspan>' % (x, pitch, esc(ln))
                           for ln in lines[1:])
            body = ('<text x="%.2f" y="%.2f" text-anchor="%s" xml:space="preserve" font-size="%s" fill="%s">%s%s</text>'
                    % (x, y0, meta["anchor"], ("%g" % size), meta["fill"], first, rest))
        else:
            body = "".join(_text_el(x, y0 + i * pitch, size, meta["fill"], meta["anchor"], ln)
                           for i, ln in enumerate(lines))
        return body, lines, pitch

    # 1) 按字号适配页高  2) 按实测水平溢出收窄行宽
    size, mw = int(meta["size"]), base_w
    body, lines, pitch = render(size, mw)
    while size > 15 and lines and (meta["y"] + (len(lines) - 1) * pitch) > Y_LIMIT:
        size -= 1
        body, lines, pitch = render(size, mw)
    if lines and (meta["y"] + (len(lines) - 1) * pitch) > Y_LIMIT:
        REPORT.append("VERT-OVER %s (%d lines, size %d)" % (page, len(lines), size))

    cand = insert_before_close(del_texts(svg, gid), gid, body)
    for _ in range(6):
        h, v = _overflow(cand, gid)
        if h <= 0:
            if v > 0:
                REPORT.append("VBOX-OVER %s %.1f%%" % (page, v * 100))
            return cand
        mw = mw * (1.0 - h - 0.02)
        body, lines, pitch = render(size, mw)
        cand = insert_before_close(del_texts(svg, gid), gid, body)
    h, v = _overflow(cand, gid)
    if h > 0:
        REPORT.append("OVERFLOW %s h=%.1f%% (%d lines, size %d)"
                      % (page, h * 100, len(lines), size))
    return cand

def del_texts(svg, gid):
    b = find_g_block(svg, gid)
    inner = svg[b[1]:b[2]]
    new = re.sub(r"<text\b[^>]*>.*?</text>", "", inner, flags=re.S)
    return svg[:b[1]] + new + svg[b[2]:]

def insert_before_close(svg, gid, xml):
    b = find_g_block(svg, gid)
    return svg[:b[2]] + xml + svg[b[2]:]

def replace_picture(svg, gid, href, x, y, w, h, mode="meet"):
    b = find_g_block(svg, gid)
    inner = svg[b[1]:b[2]]
    fr = "%.2f %.2f %.2f %.2f" % (x, y, w, h)
    new_img = ('<image data-pptx-object="picture" data-pptx-frame="%s" href="../images/%s" '
               'x="%.2f" y="%.2f" width="%.2f" height="%.2f" preserveAspectRatio="xMidYMid %s" />'
               % (fr, href, x, y, w, h, mode))
    inner2 = re.sub(r"<image\b[^>]*/>", new_img, inner)
    inner2 = re.sub(r'data-pptx-frame="[^"]*"', 'data-pptx-frame="%s"' % fr, inner2)
    svg = svg[:b[1]] + inner2 + svg[b[2]:]
    tag = re.search(r'<g\s+id="%s"[^>]*>' % re.escape(gid), svg)
    svg = svg[:tag.start()] + re.sub(r'data-pptx-frame="[^"]*"', 'data-pptx-frame="%s"' % fr, tag.group(0)) + svg[tag.end():]
    return svg

def add_picture(svg, href, x, y, w, h, pid="pic-new", mode="meet"):
    fr = "%.2f %.2f %.2f %.2f" % (x, y, w, h)
    xml = ('<g id="%s" data-pptx-object="picture" data-pptx-frame="%s">'
           '<image data-pptx-object="picture" data-pptx-frame="%s" href="../images/%s" '
           'x="%.2f" y="%.2f" width="%.2f" height="%.2f" preserveAspectRatio="xMidYMid %s" /></g>'
           % (pid, fr, fr, href, x, y, w, h, mode))
    return svg.replace("</svg>", xml + "</svg>")

# ------------------------------------------------------------ 素材

ASSETS = {
    "hw_ipc_front.png": "image3.png", "hw_ipc_side.png": "image4.png",
    "hw_mainboard.png": "image5.png", "hw_monitor.png": "image8.png",
    "hw_pci2374.png": "image9.png", "hw_pci6233a.png": "image12.png",
    "hw_switch.png": "image14.png", "hw_console_front.png": "image16.png",
    "hw_console_side.png": "image17.png", "hw_console_rack.png": "image21.png",
    "hw_cable.png": "image22.png", "hw_cable_plan.png": "image23.png",
    "hw_link.png": "image24.png",
    "sw_user_ui.png": "image27.png", "sw_elfcfg_ui.png": "image47.png",
    "sw_onestep_ui.png": "image48.png", "sw_fix_ui.png": "image50.png",
    "sw_varrd_ui.png": "image56.png", "sw_varwr_ui.png": "image57.png",
    "sw_script_ui.png": "image58.png", "sw_plot_ui.png": "image59.png",
    "sw_state_ui.png": "image68.png", "sw_net_ui.png": "image70.png",
    "sw_di_in_ui.png": "image73.png", "sw_di_out_ui.png": "image74.png",
    "sw_health_ui.png": "image78.png", "sw_report_ui.png": "image83.png",
    "sw_runlog.png": "image97.png",
    "sw_arch.emf": "image25.emf", "dg_user.emf": "image28.emf",
    "dg_sync.emf": "image46.emf", "dg_card.emf": "image69.emf",
    "dg_health.emf": "image75.emf", "dg_elf.emf": "image85.emf",
    "dg_xml.emf": "image89.emf", "dg_log.emf": "image92.emf",
}

def copy_assets():
    os.makedirs(IMG_DIR, exist_ok=True)
    for new, old in ASSETS.items():
        src, dst = os.path.join(MEDIA, old), os.path.join(IMG_DIR, new)
        if os.path.exists(src):
            shutil.copy(src, dst)
        else:
            print("MISSING", src)

# ------------------------------------------------------------ 构建

# 每页正文框宽度（单位 px）：在骨架自身 frame 的基础上只改宽度，
# 使正文列与右侧配图留出安全间距。
BODY_W = {
    "p11_hw_compose.svg": 570, "p12_pc.svg": 543, "p13_dio.svg": 543,
    "p14_serial.svg": 533, "p15_switch.svg": 543, "p16_console.svg": 440,
    "p17_cable.svg": 520, "p20_user.svg": 623, "p21_userui.svg": 440,
    "p22_sync.svg": 613, "p23_protocol.svg": 1050, "p24_config.svg": 603,
    "p25_solidify.svg": 603, "p26_runctrl.svg": 603, "p27_var.svg": 603,
    "p28_plot.svg": 613, "p29_state.svg": 537, "p30_card.svg": 603,
    "p31_comm.svg": 603, "p32_dio_ctrl.svg": 603, "p33_health.svg": 603,
    "p34_healthui.svg": 440, "p35_elf.svg": 613, "p36_xml.svg": 643,
    "p37_log.svg": 603, "p39_devlist.svg": 1050,
    "p42_quality.svg": 990, "p43_risk.svg": 990, "p44_pending.svg": 990,
}

def build_page(p):
    name = p["file"]
    src_name = p.get("src") or ("slide_%02d.svg" % p["slide"])
    svg = read(os.path.join(SRC_SVG_DIR, src_name))
    if p.get("cover"):
        svg = set_title(svg, "shape-4", p["title"], name)
        svg = set_title(svg, "shape-5", p["subtitle"], name)
        svg = set_title(svg, "shape-6", p["date"], name)
    else:
        if p.get("title") is not None:
            svg = set_title(svg, "shape-2", p["title"], name)
        if p.get("label") is not None:
            svg = set_label(svg, p["label_gid"], p["label"], name, plain=p.get("label_plain", False))
        if p.get("body"):
            bw = p.get("body_w") or BODY_W.get(name)
            if bw:
                fx, fy, fw, fh = frame_of(svg, p["body_gid"])
                svg = set_frame(svg, p["body_gid"], fx, fy, bw, fh)
            svg = set_body(svg, p["body_gid"], p["body"], page=name)
        if p.get("pic"):
            gid, href, x, y, w, h = p["pic"]
            if find_g_block(svg, gid):
                svg = replace_picture(svg, gid, href, x, y, w, h)
            else:
                svg = add_picture(svg, href, x, y, w, h, pid=gid)
        if p.get("addpic"):
            href, x, y, w, h = p["addpic"]
            svg = add_picture(svg, href, x, y, w, h)
    write(os.path.join(SVG_DIR, name), svg)

def write_notes(p):
    if not p.get("notes"):
        return
    os.makedirs(NOTES_DIR, exist_ok=True)
    write(os.path.join(NOTES_DIR, p["file"][:-4] + ".md"), p["notes"].strip() + "\n")

def build(PAGES):
    copy_assets()
    plan = {"schema": "ppt-master.roundtrip-page-plan.v1", "pages": []}
    for p in PAGES:
        if p.get("edit", True):
            build_page(p)
        plan["pages"].append({"source_slide": p["slide"], "svg": p["file"]})
        write_notes(p)
    write(os.path.join(W, "page_plan.json"), json.dumps(plan, ensure_ascii=False, indent=1))
    print("pages:", len(PAGES))
    if REPORT:
        print("--- 需关注 (%d) ---" % len(REPORT))
        for r in REPORT:
            print("  " + r)
    else:
        print("no capacity warnings")
