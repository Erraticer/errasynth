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
#   depth   唯一一颗旋钮：调外带的替换比（0 = 留原音，1 = 搬干净）
#
#   ┌────────────┬───────────────────────┬───────┐
#   │            │                       │       │
#   │  12 个琴键  │   输入谱 + 两条线 + EQ  │ depth │
#   │            │   240 Hz      2.4 kHz │       │
#   └────────────┴───────────────────────┴───────┘
#
# ★ 2026-11-09 深夜：从「六颗旋钮 2 列 × 3 行」收到「只剩 depth 一颗」。
#   用户的原话是"右侧旋钮感觉太密集了，不够简洁""我希望右侧只有一个depth"。
#   诊断：六颗里**四颗与图形重复** —— lo / hi 就是谱窗里那两条线，eqFreq /
#   eqGain 就是那个节点；只有 depth（每带的替换比）和 eqQ 在图上表达不出来。
#   现在 eq 的 Q 也交给滚轮，所以右边只需要 depth。
#
#   代价必须写在明处：**撤掉旋钮等于撤掉这张卡上的调制落点**。
#   模块旋钮是 SlotKnob（同时是 ModDropTarget），LFO 拖上去才连得上，
#   调制环也只画在旋钮周围。lo / hi / eqFreq / eqGain / eqQ 的参数与调制槽
#   （user_mod_<位>_param_1..8，按字母序取前 8 个）都还在，MATRIX 页仍能指派
#   和查看，但这张卡上不再有落点、也看不到调制带。
#
# ★ 别把"删 param 条目"当成"删旋钮"：宿主是先给每个参数建旋钮、再由 sidecar
#   挪位（layoutFromSidecar 末尾："a cell the sidecar does not mention keeps
#   its grid position"）。真正让参数不建旋钮的是 preScanWidgets() 里的
#   isWidgetParam()，它只看 keys / range / eq 三个数组。所以 eq 三个参数虽然没有
#   旋钮了，仍要留在 range 的 `eq` 数组里 —— 那是它们唯一的"我不是旋钮"声明。
#
# ★ rows 只决定**卡片高度**，不是内容高度。rows=3 的卡片 ~240 px，
#   两颗框（204 px 高）正好居中，上下留白对称。
# ★ 键盘 290 × 137：白键 41 × 137 ≈ 1:3.3，真琴俯视约 1:3.5。
# ★ range 的 rect 比 keys 高 13 px：那 13 px 是**读数行**，画在窗口外面。
#   画在窗口里会压在频谱上 —— 谱的底部正是能量最大的地方。
# ★ 底部收在 0.840：卡片可视区只到 0.85（y > 0.85 会被卡片裁掉，踩过两次）。
# ★ range 宽度从 0.380 加到 0.455：六颗旋钮撤掉后空出来的地方还给谱窗。
#   谱窗越宽，两条边界线和 EQ 节点越好点到（节点命中圈只有 ~9 px）。
#
# 用法： python faust/tools/build_scale_ui.py
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
FAUST = os.path.dirname(HERE)
UI = os.path.join(FAUST, 'out', 'scale_lock', 'scale_lock.ui.json')

KEYS = [f'pc{k:02d}' for k in range(1, 13)]

# 唯一一颗旋钮。格高 0.300（≈ 68 px）比原来的 0.255 略高：单独一颗时有空间，
# 也把它钉成卡片的视觉重心。垂直居中于两颗框（框 0.190..0.795，中心 0.4925）。
KNOB_X, KNOB_Y, KNOB_W, KNOB_H = 0.830, 0.345, 0.105, 0.300

items = [
    {'keys':  KEYS,          'rect': [0.030, 0.190, 0.290, 0.605]},
    #  `eq` 是 [位置, 增益, Q]：RangeAxis 会在同一个窗口里画一条响应曲线
    #  + 一个可拖节点（横 = 位置、纵 = 增益、滚轮 = Q）。
    #  ★ 三个参数留在这个数组里，不是为了画三个控件，而是为了让它们
    #    **不再是旋钮**（见文件头"别把删 param 条目当成删旋钮"）。
    {'range': ['lo', 'hi'], 'eq': ['eqFreq', 'eqGain', 'eqQ'],
     'rect': [0.340, 0.190, 0.455, 0.640]},

    {'param': 'depth', 'rect': [KNOB_X, KNOB_Y, KNOB_W, KNOB_H]},
]

os.makedirs(os.path.dirname(UI), exist_ok=True)
with open(UI, 'w', encoding='utf-8', newline='\n') as f:
    json.dump({'canvas': {'rows': 3, 'items': items}}, f, indent=1)
    f.write('\n')
print(f'ui.json  {len(items)} 项 → {UI}')
