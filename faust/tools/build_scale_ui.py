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
#   knobs   谱窗下面一行显式摆放的旋钮（这一行是这页唯一的调制落点）
#   depth   唯一一颗只在右边的旋钮：调外带的替换比（0 = 留原音，1 = 搬干净）
#
#   ┌────────────┬───────────────────────┬───────┐
#   │            │                       │       │
#   │  12 个琴键  │   输入谱 + 两条线 + EQ  │ depth │
#   │            │   240 Hz      2.4 kHz │       │
#   │            │  LOW HIGH FREQ GAIN Q │       │
#   └────────────┴───────────────────────┴───────┘
#
# ★ 2026-11-09 深夜：从「六颗旋钮 2 列 × 3 行」收到「只剩 depth 一颗」。
#   用户的原话是"右侧旋钮感觉太密集了，不够简洁""我希望右侧只有一个depth"。
#   诊断：六颗里**四颗与图形重复** —— lo / hi 就是谱窗里那两条线，eqFreq /
#   eqGain 就是那个节点；只有 depth（每带的替换比）和 eqQ 在图上表达不出来。
#   现在 eq 的 Q 也交给滚轮，所以右边只需要 depth。
#
# ★ 2026-11-10 晚：谱窗下面补回**五颗**旋钮（`knobs`），这一轮改的是落点。
#   上一版把调制落点放在谱窗里（RangeAxis 自己当 ModDropTarget，一个组件对
#   五个目标，拖动时在节点旁浮出 FREQ/GAIN/Q 三颗牌）。实测手感不好：节点
#   直径 12 px、两条线只有 1 px，而且挂调制本来是全 App 零决策的动作"拖到
#   旋钮上"，到这里变成了先瞄准、再二次选择。用户的判断是"直接用 lfo 挂接
#   图形化界面可能有点不便操作和反直观"，然后选了"5 颗旋钮嵌在谱窗底部"。
#   ★ 宽度账：五颗不是密度问题。0.455 × 672 = 306 px，306 / 5 = 61 px 一颗，
#     和右侧 depth 的 60 px 格位同宽。之前"太密"是因为六颗塞进 9% 的宽度。
#   ★ 高度账：一行 36 px（24 旋钮 + 12 名字），曲线区 131 → 95 px。省不回来
#     —— moddrag::kCollarMinDialSize = 22，再小就没有调制环，也就没有落点。
#     行高与颗数无关（3 颗也是 36），所以"只放 EQ 三颗"省不了高度。
#
# ★ 别把"删 param 条目"当成"删旋钮"：宿主是先给每个参数建旋钮、再由 sidecar
#   挪位（layoutFromSidecar 末尾："a cell the sidecar does not mention keeps
#   its grid position"）。真正让参数不建旋钮的是 preScanWidgets() 里的
#   isWidgetParam()，它看 keys / range / eq / knobs 四个数组。所以 eq 三个参数
#   虽然没有格位旋钮了，仍要留在 range 的 `eq` 数组里 —— 那是它们唯一的
#   "我不是格位旋钮"声明；`knobs` 里那五个同理。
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

#  内容区：默认窗口（1593 × 1094）下是 1028 × 204，见 UserModulesPage.h 的
#  resized()。下面全部按**像素**写，再换成 0..1 的分数 —— 一列数字直接读得懂，
#  不用先心算"这个 0.4635 到底是多高"。
CW, CH = 1028.0, 204.0


def px(x, y, w, h):
    return [round(x / CW, 6), round(y / CH, 6), round(w / CW, 6), round(h / CH, 6)]


#  ★ 2026-11-11（用户："感觉琴键变高好丑，要么让琴键变宽一点，要么别那么高，
#    原来的比例就很好"）：上一版的提案只加高不加宽，琴键从 298×123 变成
#    300×180，宽高比 2.42 → 1.67，12 个键一下变得又瘦又长 —— 像竖着摆的
#    一根根条子，不像键盘。
#
#    这一版把"比例不变"当成约束来解：比例锁定 2.42（就是原来那个），高度
#    撑满内容区 192，宽度于是只能是 465。于是四周的空白没了，琴键却还是
#    原来那个形状 —— 用户要的两件事（更宽 / 别那么高）在这里其实是同一件：
#    形状对了，"高"就不再是问题。
KEYS_W, KEYS_H = 465, 192
KNOB_X, KNOB_Y, KNOB_W, KNOB_H = 918.0, 62.0, 98.0, 80.0

items = [
    {'keys':  KEYS,          'rect': px(12, 6, KEYS_W, KEYS_H)},
    #  `eq` 是 [位置, 增益, Q]：RangeAxis 会在同一个窗口里画一条响应曲线
    #  + 一个可拖节点（横 = 位置、纵 = 增益、滚轮 = Q）。
    #  ★ 三个参数留在这个数组里，不是为了画三个控件，而是为了让它们
    #    **不再是旋钮**（见文件头"别把删 param 条目当成删旋钮"）。
    #  ★ 118 px 高（去掉 13 px 读数行还剩 105 px 给曲线，原来只有 81 px）。
    #    宽度从 511 收到 417：琴键按 2.42 撑高之后要吃掉 102 px，而这 102 px
    #    只能从谱窗这里匀 —— 417 / 5 = 83 px 一颗旋钮，仍然比 54 px 的盘宽。
    {'range': ['lo', 'hi'], 'eq': ['eqFreq', 'eqGain', 'eqQ'],
     'rect': px(491, 8, 417, 118)},

    #  ---- 谱窗下面那行：五颗旋钮 ---------------------------------------
    #  ★ 2026-11-10 晚（用户："5 颗旋钮嵌在谱窗底部…开干吧"）：这一行就是这张
    #    卡上**唯一**的调制落点。谱窗本身不再接拖动（RangeAxis::wantsDragAt
    #    返回 false），因为"一个圆点压着三个参数"只能靠二次选择，而挂调制在
    #    这个 App 里处处是"拖到旋钮上"的零动作。
    #  ★ 2026-11-11：这一行和谱窗现在是**一块板**。卡片在 paint() 里把两者
    #    的并集画成一层圆角底色（ModuleCard::paintCanvasPanel），谱窗因此把
    #    自己那层填色关掉（RangeAxis::ownPlate_）—— 否则就是"窗中窗"：两块
    #    同色矩形各自带圆角，交界那两道线比不画还显眼。
    #  ★ 66 px 高 = 54 px 旋钮 + 12 px 名字。旋钮从 24 px 长到 54 px：
    #    417 / 5 = 83 px 一格，横向从来不是瓶颈（原来也不是，见文件头），
    #    卡着的只有高度。谱窗让出 12 px、四周空白收掉之后才腾出这 66 px。
    #  ★ 名字 10 px 而不是 9.5：旋钮大了一倍，9.5 的字在下面显得空心。
    #  ★ `labels` 是可选的显示名覆盖。参数自带的是技术名（eqFreq），不写也
    #    不会坏，只是读起来更像代码。
    {'knobs': ['lo', 'hi', 'eqFreq', 'eqGain', 'eqQ'],
     'labels': {'lo': 'LOW', 'hi': 'HIGH', 'eqFreq': 'FREQ',
                'eqGain': 'GAIN', 'eqQ': 'Q'},
     'rect': px(491, 130, 417, 66)},

    #  depth：唯一一颗只在右边的旋钮。104 × 80 → 旋钮 68 px（原来 49）。
    #  y 与左边那块板居中对齐（板 3..201，中心 102；这里 62 + 40 = 102）。
    {'param': 'depth', 'rect': px(KNOB_X, KNOB_Y, KNOB_W, KNOB_H)},
]

os.makedirs(os.path.dirname(UI), exist_ok=True)
with open(UI, 'w', encoding='utf-8', newline='\n') as f:
    json.dump({'canvas': {'rows': 3, 'items': items}}, f, indent=1)
    f.write('\n')
print(f'ui.json  {len(items)} 项 → {UI}')
