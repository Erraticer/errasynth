#!/usr/bin/env python3
# faust/tools/build_scale_ui.py —— 生成 scale_lock.ui.json
#
# 这个脚本原来是生成 120 行 bargraph 表头 + ui.json 的。表头已经删了（见
# scale_lock.dsp 里的注释），所以现在它只做一件事：把卡片布局写成 sidecar。
#
# 卡片内容区是 4 行 × 68 px = 272 px 高，坐标全部是 0..1 的分数，见
# Source/ui/UserModulesPage.h 的 canvasRectOf()。四个条目：
#
#   keys    一个八度的 12 个音级开关，7 白 5 黑，点一下切换（PianoKeys）
#   amount  处理程度：0 = 不动音高，1 = 完全吸到最近的调内半音
#   mix     干湿比
#   range   lo / hi 两条可拖竖线，画在对数 Hz 轴上（RangeAxis）
#
# ★ lo / hi 不再是旋钮：它们在这张卡上出现两次会很怪（同一个参数两种样子），
#   所以 range 条目把这两个参数**从旋钮格位里摘掉** —— 摘除动作在
#   UserModulesPage::preScanWidgets() 里做，读的就是这个文件。
#
# 用法： python faust/tools/build_scale_ui.py
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
FAUST = os.path.dirname(HERE)
UI = os.path.join(FAUST, 'out', 'scale_lock', 'scale_lock.ui.json')

# 布局：从左到右三块，一块一件事，三块的中线对齐在卡片正中间。
#
#   ┌──────────────┬─────────────────┬──────────┐
#   │  一个八度     │  ●───────────●  │ (amt)    │
#   │  12 个琴键    │  65 Hz   1976   │ (mix)    │
#   └──────────────┴─────────────────┴──────────┘
#
# ★ 极简，所以留白是刻意留的：三块都不铺满高度，各自按内容定尺寸，然后
#   **中线对齐**并居中。上一版把每块拉到 0.84 高、横向铺满，反而显得挤。
# ★ rows 的作用是**卡片高度**，不是内容高度。rows=2 那版卡片只有 170 px，
#   页面下方空出一条 85 px 的带子（卡片区是固定高度，卡片自己缩了），看着
#   像渲染漏了；rows=3 的卡片 ~240 px，正好填满，多出来的高度变成上下对称
#   的留白。所以：卡片用 3 行，内容只占中间 62%。
# ★ 键盘 345 × 143：白键 49 × 143 ≈ 1:2.9，真琴俯视约 1:3.5。rows=4 那版
#   是 49 × 225（1:4.6），像面条。
# ★ 范围轴只有一条细轨加两个把手 —— 不需要 500 px 宽，414 px 够读也够拖。
# ★ 内容区（rows=3）实测 199..426，高 227 px。
#   居中 = (227 - 141) / 2 = 43 px = 0.19。实测上下留白 50 : 50。
KEYS = [f'pc{k:02d}' for k in range(1, 13)]

# 2026-11-09：范围轴改成一块**显示窗口**（里面画输入谱 + 两条贯穿竖线），
# 不再是"一条轨加两个点"。窗口要有面积才看得见谱，所以它现在跟琴键一样高：
#
#   ┌──────────────┬─────────────────────┬──────┬──────┐
#   │  一个八度     │  谱 + 两条竖线       │ amt  │ mix  │
#   │  12 个琴键    │  240 Hz    2.4 kHz  │      │      │
#   └──────────────┴─────────────────────┴──────┴──────┘
#
# ★ range 的 rect 比 keys 高 13 px：那 13 px 是**读数行**，画在窗口外面。
#   画在窗口里会压在频谱上 —— 谱的底部正是能量最大的地方。
# ★ 底部收在 0.830：卡片可视区只到 0.85（y > 0.85 会被卡片裁掉，踩过两次）。
items = [
    {'keys':  KEYS,          'rect': [0.040, 0.190, 0.300, 0.605]},
    {'range': ['lo', 'hi'],  'rect': [0.380, 0.190, 0.360, 0.640]},
    {'param': 'depth',       'rect': [0.780, 0.225, 0.080, 0.550]},
    {'param': 'mix',         'rect': [0.880, 0.225, 0.080, 0.550]},
]

os.makedirs(os.path.dirname(UI), exist_ok=True)
with open(UI, 'w', encoding='utf-8', newline='\n') as f:
    json.dump({'canvas': {'rows': 3, 'items': items}}, f, indent=1)
    f.write('\n')
print(f'ui.json  {len(items)} 项 → {UI}')
