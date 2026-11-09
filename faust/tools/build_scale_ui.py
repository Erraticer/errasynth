#!/usr/bin/env python3
# faust/tools/build_scale_ui.py —— 生成 scale_lock.ui.json
#
# 这个脚本原来是生成 120 行 bargraph 表头 + ui.json 的。表头已经删了（见
# scale_lock.dsp 里的注释），所以现在它只做一件事：把卡片布局写成 sidecar。
#
# 卡片内容区是 4 行 × 68 px = 272 px 高，坐标全部是 0..1 的分数，见
# Source/ui/UserModulesPage.h 的 canvasRectOf()。
#
#   keys    一个八度的 12 个音级开关，7 白 5 黑，点一下切换（PianoKeys）
#   range   lo / hi 两条可拖竖线，画在对数 Hz 轴上（RangeAxis）；中间画输入谱
#   eq      （range 的可选字段）三个 EQ 参数 → 同一窗口里多一条响应曲线
#           + 一个可拖节点：横拖改位置、竖拖改增益、滚轮改 Q、双击增益归零
#   六个旋钮  depth / lo / hi ＋ EQ 的 freq / Q / gain
#
# ★ 2026-11-09 晚：布局从「一横排 4 个格」改成「2 列 × 3 行」。
#   起因是 lo / hi 也各要一个旋钮（用户："那两个框也可以弄成可以旋钮调节的"，
#   指的是谱窗里的两条线，希望另有两个旋钮精调），加上 EQ 三个、depth 一个，
#   一共六个。一横排 6 × 84 = 504 px 会把两个框挤掉三成宽度；2 列 × 3 行
#   只吃 168 px，而卡片本来就有 3 行（68 × 3 = 204 px）的高度可用。
#
#   ┌────────────┬──────────────────┬──────┬──────┐
#   │            │                  │ depth│ eqF  │
#   │  12 个琴键  │  输入谱 + 两条线   ├──────┼──────┤
#   │            │  240 Hz   2.4 kHz │  lo  │ eqQ  │
#   │            │                  ├──────┼──────┤
#   │            │                  │  hi  │ eqG  │
#   └────────────┴──────────────────┴──────┴──────┘
#
#   左列是"这台机器做什么"（强度 + 处理范围），右列是"EQ"（位置、Q、上下）。
#   两列都自下而上排，和面板上其它卡片一致。
#
# ★ lo / hi 现在**同时**出现在 range 和 param 里 —— 这是故意的，也是
#   preScanWidgets() 唯一要特判的地方：range 独占的参数才退出旋钮网格，
#   被 param 显式认领的不退。见那个函数的注释。
#
# ★ rows 只决定**卡片高度**，不是内容高度。rows=3 的卡片 ~240 px，
#   内容（204 px 的旋钮列）正好填满，多出来的变成上下对称留白。
# ★ 键盘 290 × 137：白键 41 × 137 ≈ 1:3.3，真琴俯视约 1:3.5。
# ★ range 的 rect 比 keys 高 13 px：那 13 px 是**读数行**，画在窗口外面。
#   画在窗口里会压在频谱上 —— 谱的底部正是能量最大的地方。
# ★ 底部收在 0.840：卡片可视区只到 0.85（y > 0.85 会被卡片裁掉，踩过两次）。
#
# 用法： python faust/tools/build_scale_ui.py
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
FAUST = os.path.dirname(HERE)
UI = os.path.join(FAUST, 'out', 'scale_lock', 'scale_lock.ui.json')

KEYS = [f'pc{k:02d}' for k in range(1, 13)]

# 六个旋钮：左列三个（depth / lo / hi），右列三个（EQ）。
# 格宽 0.090、格高 0.300（≈ 90 × 68 px @ 1000 × 227 的内容区）。
COL1, COL2 = 0.762, 0.852
ROW1, ROW2, ROW3 = 0.110, 0.395, 0.680
CW, CH = 0.090, 0.255

items = [
    {'keys':  KEYS,          'rect': [0.030, 0.190, 0.290, 0.605]},
    #  `eq` 是 [位置, 增益, Q]：RangeAxis 会在同一个窗口里画一条响应曲线
    #  + 一个可拖节点（横 = 位置、纵 = 增益、滚轮 = Q）。
    #  ★ 三个 EQ 旋钮仍然保留 —— 节点给的是"看着调"，旋钮给的是"读着调"，
    #    两边写同一个参数。
    {'range': ['lo', 'hi'], 'eq': ['eqFreq', 'eqGain', 'eqQ'],
     'rect': [0.340, 0.190, 0.380, 0.640]},

    {'param': 'depth',       'rect': [COL1, ROW1, CW, CH]},
    {'param': 'lo',          'rect': [COL1, ROW2, CW, CH]},
    {'param': 'hi',          'rect': [COL1, ROW3, CW, CH]},

    {'param': 'eqFreq',      'rect': [COL2, ROW1, CW, CH]},
    {'param': 'eqQ',         'rect': [COL2, ROW2, CW, CH]},
    {'param': 'eqGain',      'rect': [COL2, ROW3, CW, CH]},
]

os.makedirs(os.path.dirname(UI), exist_ok=True)
with open(UI, 'w', encoding='utf-8', newline='\n') as f:
    json.dump({'canvas': {'rows': 3, 'items': items}}, f, indent=1)
    f.write('\n')
print(f'ui.json  {len(items)} 项 → {UI}')
