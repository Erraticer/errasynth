#!/usr/bin/env python3
"""把若干张页面截图拼成一面墙 —— 用于「十页放在一起像不像一个产品」的判断。

为什么需要单独一个脚本：单张图看不出跨页问题。密度差、配色漂移、卡片层次
这些只有并排才暴露；而并排之后人眼会在 2 秒内给出判断，比逐页看十遍准。

用法：
  python tools/page_wall.py --shots _zt_scratch/shots/s1_*.png --out wall.png
  python tools/page_wall.py --shots a.png b.png c.png --cols 2 --scale 0.5
  python tools/page_wall.py --shots _zt_scratch/shots/s1_*.png --crop top:0.55

★ 注意：不同页面的 snapshot 尺寸并不相同（AI 页 1060x567，其余 1060x311），
  所以墙里会被缩放到不同的高度。这不是 bug —— 它恰好把「页面组件高度不一致」
  这件事可视化出来了。要看铺满效果请用真窗口图（shot_win.py）。
"""

import argparse
import glob
import os
import sys

try:
    from PIL import Image
except ImportError:
    print("需要 Pillow：pip install pillow", file=sys.stderr)
    sys.exit(2)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--shots", nargs="+", required=True, help="图片路径，支持通配符")
    ap.add_argument("--out", default="page_wall.png")
    ap.add_argument("--cols", type=int, default=2)
    ap.add_argument("--scale", type=float, default=0.52, help="每张的缩放系数")
    ap.add_argument("--gap", type=int, default=8)
    ap.add_argument("--bg", default="f0f0f2", help="背景色 hex（不带 #）")
    ap.add_argument("--crop", help="只取顶部比例，如 top:0.55（看标题区时有用）")
    ap.add_argument("--label", action="store_true", help="在每张左上角贴文件名（白底黑字小条）")
    args = ap.parse_args()

    paths = []
    for pat in args.shots:
        hits = sorted(glob.glob(pat))
        paths.extend(hits if hits else ([pat] if os.path.exists(pat) else []))
    if not paths:
        print("没有找到任何图片", file=sys.stderr)
        return 2

    crop_frac = None
    if args.crop:
        _, v = args.crop.split(":")
        crop_frac = float(v)

    imgs = []
    for p in paths:
        try:
            im = Image.open(p).convert("RGB")
        except Exception as e:
            print("skip %s: %s" % (p, e), file=sys.stderr)
            continue
        if crop_frac:
            im = im.crop((0, 0, im.width, int(im.height * crop_frac)))
        imgs.append((os.path.basename(p), im))
    if not imgs:
        return 2

    cell_w = int(max(i.width for _, i in imgs) * args.scale)
    cell_h = int(max(i.height for _, i in imgs) * args.scale)
    cols = max(1, args.cols)
    rows = (len(imgs) + cols - 1) // cols
    bg = tuple(int(args.bg[i:i + 2], 16) for i in (0, 2, 4))

    wall = Image.new("RGB", (cols * cell_w + (cols + 1) * args.gap,
                             rows * cell_h + (rows + 1) * args.gap), bg)

    for idx, (name, im) in enumerate(imgs):
        r, c = divmod(idx, cols)
        x = args.gap + c * (cell_w + args.gap)
        y = args.gap + r * (cell_h + args.gap)
        w = max(1, int(im.width * args.scale))
        h = max(1, int(im.height * args.scale))
        wall.paste(im.resize((w, h), Image.LANCZOS), (x, y))
        if args.label:
            # 用一条 3px 的黑条代替文字：不依赖字体，也能看出每张的起点
            for yy in range(y, min(y + 3, wall.height)):
                for xx in range(x, min(x + min(90, w), wall.width)):
                    wall.putpixel((xx, yy), (40, 44, 52))

    wall.save(args.out)
    print("%d 张 -> %s  %dx%d  (每格 %dx%d, %d 列)"
          % (len(imgs), args.out, wall.width, wall.height, cell_w, cell_h, cols))
    print("尺寸明细（不一致说明页面组件高度不同，这本身是评估项）:")
    for name, im in imgs:
        print("  %-40s %dx%d" % (name, im.width, im.height))
    return 0


if __name__ == "__main__":
    sys.exit(main())
