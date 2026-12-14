# -*- coding: utf-8 -*-
import os, sys, io
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', errors='replace')

from wdeck_engine import build
from wdeck_data_a import PAGES_A
from wdeck_data_b import PAGES_B

PAGES = PAGES_A + PAGES_B
build(PAGES)
for i, p in enumerate(PAGES, 1):
    print("%2d  %-22s <- slide %-2s %s" % (i, p["file"], p["slide"], "" if p.get("edit", True) else "(原生直通)"))
