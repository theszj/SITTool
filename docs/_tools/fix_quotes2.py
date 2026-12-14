# -*- coding: utf-8 -*-
"""把中文内容里误用的直引号替换为全角引号，避免破坏 Python 字符串。"""
import io, sys, re
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', errors='replace')

PAIRS = [
    '请求—应答', 'CPU类型—ELF文件路径', '下发—比对—状态更新', '读取值',
    '飞控计算机—CPU—通信端口', '全部终止', '变量名—类型定义', '变量—地址',
    '用户管理—软件主控界面—飞控计算机', '读内存、写内存的地址基准',
    '一次下发、多机同时生效',
]
for p in ['wdeck_data_a.py', 'wdeck_data_b.py']:
    t = open(p, encoding='utf-8').read()
    for s in PAIRS:
        t = t.replace('"%s"' % s, '“%s”' % s)
    open(p, 'w', encoding='utf-8').write(t)
    print('fixed', p)

import py_compile
for p in ['wdeck_data_a.py', 'wdeck_data_b.py', 'wdeck_engine.py']:
    try:
        py_compile.compile(p, doraise=True)
        print('OK   ', p)
    except Exception as e:
        print('FAIL ', p, e)
