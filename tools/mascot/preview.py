#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把一个 mascot 包渲染成一张能直接双击播放的 preview.html。

    python tools/mascot/preview.py <包目录> [-o 输出.html] [--bpm 128] [--zoom 3]

为什么是 HTML 而不是 GIF：
  * **零依赖**。这里只用标准库；作者机器上不需要 Pillow、不需要装插件。
  * **真的在窗口比例里看**。引擎把帧画进的是一个 120×120 的窗口：内边距 6、
    底部 BPM 条 20，剩下的 108×88 才是画布。这一步在 HTML 里能 1:1 复现，
    而 GIF 只能给你一张脱离上下文的图。
  * 可以暂停、拖 BPM、逐帧看——作者常问的就是「第 5 帧到底有没有被播到」。

图片以 base64 内嵌，所以产出的 HTML 是**单文件**，发给别人也不会丢图。

时序（与引擎一致，Source/ui/MascotPack.h）：
  active  loop.unit=beats   → 一帧 = 60000/bpm/loop/帧数 毫秒
          loop.unit=seconds → 一帧 = loop*1000/帧数
  idle    loop.unit=beats   → 引擎给 idle 的固定 2.6 s（宿主没跑的时候没有拍）
          loop.unit=seconds → loop*1000/帧数
"""

import argparse
import base64
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from validate import load_clip, Report            # 同一套读帧规则，避免两份实现

# 与 ErraSynthEditor.cpp 的三个常量一致。改引擎时必须一起改，否则预览会开始骗人。
WINDOW = 120     # kMascotSize
INSET = 6        # reduced(6, 6)
BPM_STRIP = 20   # kBpmStrip

# 引擎给 idle 的兜底秒数（Pack::idleLoopSeconds）
IDLE_FALLBACK_SECONDS = 2.6

STATE_ORDER = ("idle", "active")


def frame_seconds(clip, bpm, state):
    n = len(clip["frames"])
    if n == 0:
        return 0.0
    if clip["unit"] == "beats":
        if state == "idle":
            return IDLE_FALLBACK_SECONDS / n
        return (60.0 / bpm) * clip["loop"] / n
    return clip["loop"] / n


def load(pack, rep):
    with open(os.path.join(pack, "mascot.json"), encoding="utf-8-sig") as f:
        man = json.load(f)

    canvas = tuple(man["canvas"])
    clips = {}

    # sheet 包的一整张图被所有帧共用，所以**一张图只内嵌一次**：帧里存的是
    # 图片在 IMAGES 里的下标 + 格子坐标。否则 8 帧就等于把同一张图抄 8 遍，
    # HTML 会白白大八倍。
    ids, images = {}, []

    def image_id(path):
        if path not in ids:
            ids[path] = len(images)
            with open(path, "rb") as fh:
                images.append(base64.b64encode(fh.read()).decode("ascii"))
        return ids[path]

    for state in STATE_ORDER:
        spec = man.get("states", {}).get(state)
        if not isinstance(spec, dict):
            continue
        r = load_clip(pack, spec, state, canvas, rep)
        if r is None:
            continue
        frames, (pw, ph), _scale, _kinds = r

        out = []
        for f in frames:
            e = {"i": image_id(f.path), "name": f.label}
            if f.grid is not None:
                e["g"] = list(f.grid)             # [cols, rows, col, row]
            out.append(e)

        loop = spec.get("loop", {})
        clips[state] = {
            "frames": out,
            "size": [pw, ph],
            "unit": loop.get("unit", "beats"),
            "loop": float(loop.get("value", 1.0)),
        }

    return man, canvas, clips, images


HTML = """<!DOCTYPE html>
<meta charset="utf-8">
<title>%(title)s — mascot preview</title>
<style>
  :root {
    --card: #e8ecf4;      /* kWidgetBg */
    --border: #bcc6d6;    /* kBody */
    --ink: #55606f;
    --page: #f5f7fa;
  }
  * { box-sizing: border-box; }
  body {
    margin: 0; padding: 28px; background: var(--page); color: var(--ink);
    font: 13px/1.6 "Cascadia Mono", Consolas, "Microsoft YaHei UI", sans-serif;
  }
  h1 { font-size: 15px; margin: 0 0 4px; color: #2b3442; }
  .sub { color: #8794a8; margin-bottom: 22px; }
  .row { display: flex; gap: 28px; align-items: flex-start; flex-wrap: wrap; }
  /* 引擎真实窗口：120×120，圆角 10，内边距 6，底部 BPM 条 20 */
  .window {
    position: relative; background: var(--card);
    border: 1px solid var(--border); border-radius: %(radius)spx;
    overflow: hidden; flex: none;
    width: %(win)spx; height: %(win)spx;
  }
  .stage {
    position: absolute; left: %(inset)spx; top: %(inset)spx;
    width: %(stage_w)spx; height: %(stage_h)spx;
    outline: 1px dashed %(guide)s; outline-offset: 0;
  }
  .stage.noguide { outline: none; }
  /* 一帧一个"取景框"：帧序列版是整张图，sheet 版是图里的一格。
     两种都用同一个占位盒子，图在里面按格偏移——切格不能有半像素误差。 */
  .view { position: relative; overflow: hidden; width: 100%%; height: 100%%; }
  .view img { position: absolute; display: block; }
  .bpm {
    position: absolute; left: %(inset)spx; bottom: %(inset)spx;
    width: %(stage_w)spx; height: %(strip)spx;
    display: flex; align-items: center; justify-content: center;
    font-size: %(bpmsize)spx; color: rgba(85,96,111,.7);
  }
  .meta { min-width: 260px; }
  .meta div { margin-bottom: 2px; }
  .kv { color: #2b3442; }
  .controls { margin: 18px 0 8px; display: flex; gap: 10px; align-items: center; flex-wrap: wrap; }
  button, input[type=range] { font: inherit; }
  button {
    background: #fff; border: 1px solid var(--border); border-radius: 6px;
    padding: 4px 12px; cursor: pointer; color: #2b3442;
  }
  button.on { background: #2b3442; color: #fff; border-color: #2b3442; }
  .strip { display: flex; gap: 6px; flex-wrap: wrap; margin-top: 6px; }
  .cell { text-align: center; }
  .cell .view { background: var(--card); border-radius: 4px; }
  .cell span { font-size: 11px; color: #8794a8; }
  .cell.now .view { outline: 2px solid #2b3442; }
  .cell.now span { color: #2b3442; }
  .warn { color: #a2603a; }
</style>

<h1>%(name)s</h1>
<div class="sub">%(desc)s</div>

<div class="row">
  <div class="window">
    <div class="stage" id="stage"><div class="view" id="pic"></div></div>
    <div class="bpm" id="bpm"></div>
  </div>

  <div class="meta">
    <div>画布 <span class="kv">%(cw)d × %(ch)d</span> 逻辑像素</div>
    <div>交付 <span class="kv">%(pw)d × %(ph)d</span> px（%(scale)dx）</div>
    <div>状态 <span class="kv" id="states"></span></div>
    <div>时序 <span class="kv" id="timing"></span></div>
    <div style="margin-top:12px;color:#8794a8">
      虚线是画布边界。角色画到边界外会被裁掉——<br>
      引擎按 108×88 等比居中放，不拉伸。
    </div>
  </div>
</div>

<div class="controls">
  <button id="play" class="on">暂停</button>
  <span>状态</span><span id="tabs"></span>
  <label>BPM <input id="bpmr" type="range" min="60" max="200" value="%(bpm)d" style="width:120px"></label>
  <span class="kv" id="bpmv"></span>
  <label><input id="guide" type="checkbox" checked> 画布参考线</label>
</div>

<div class="strip" id="strip"></div>
<div id="err" class="warn"></div>

<script>
const CLIPS = %(clips)s;
const IMAGES = %(images)s;      // 每张 PNG 只内嵌一次，帧里存下标
const ORDER = %(order)s;
const STAGE_W = %(sw)s, STAGE_H = %(sh)s;   // 108×88 那个舞台的实际像素
const THUMB_W = 54;
let bpm = %(bpm)d;

function frameMs(state) {
  const c = CLIPS[state], n = c.frames.length;
  if (!n) return 0;
  if (c.unit === "beats") {
    // 引擎给 idle 的固定 2.6 s：宿主停着的时候没有拍可跟
    if (state === "idle") return (%(idle)s * 1000) / n;
    return (60000 / bpm) * c.loop / n;
  }
  return (c.loop * 1000) / n;
}

function fmt(ms) { return ms >= 1000 ? (ms/1000).toFixed(2) + " s" : ms.toFixed(0) + " ms"; }

let state = ORDER.includes("active") ? "active" : "idle";
let idx = 0, acc = 0, last = 0, playing = true;

const pic = document.getElementById("pic");
const strip = document.getElementById("strip");
const stage = document.getElementById("stage");

// 一帧放进 w×h 的框里：等比居中（引擎是 RectanglePlacement::centred）。
// 帧序列版整张图就是一帧；sheet 版把整张图放大到 cols×rows 倍，再按格子
// 的坐标平移——所以看到的永远是那一格，且没有半像素缩放。
function shot(f, c, w, h) {
  const k = Math.min(w / c.size[0], h / c.size[1]);
  const dw = c.size[0] * k, dh = c.size[1] * k;
  const ox = (w - dw) / 2, oy = (h - dh) / 2;
  const g = f.g || [1, 1, 0, 0];          // [cols, rows, col, row]
  return '<img src="data:image/png;base64,' + IMAGES[f.i] + '" style="left:' +
         (ox - g[2] * dw) + 'px;top:' + (oy - g[3] * dh) + 'px;width:' +
         (dw * g[0]) + 'px;height:' + (dh * g[1]) + 'px">';
}

function showStrip() {
  const c = CLIPS[state];
  const th = THUMB_W * c.size[1] / c.size[0];
  strip.innerHTML = "";
  c.frames.forEach(function (f, i) {
    const d = document.createElement("div");
    d.className = "cell" + (i === idx ? " now" : "");
    d.innerHTML = '<div class="view" style="width:' + THUMB_W + 'px;height:' +
                  th + 'px">' + shot(f, c, THUMB_W, th) + '</div><span>' +
                  f.name + '</span>';
    strip.appendChild(d);
  });
}

function render() {
  const c = CLIPS[state];
  pic.innerHTML = shot(c.frames[idx], c, STAGE_W, STAGE_H);
  Array.prototype.forEach.call(strip.children, function (cell, i) {
    cell.classList.toggle("now", i === idx);
  });
  const n = c.frames.length;
  document.getElementById("timing").textContent =
      c.unit + " " + c.loop + " → " + n + " 帧 × " + fmt(frameMs(state));
  document.getElementById("bpm").textContent = bpm.toFixed(1) + " BPM";
}

function setState(s) {
  state = s; idx = 0; acc = 0;
  showStrip(); render(); highlight();
}

function highlight() {
  Array.prototype.forEach.call(document.getElementById("tabs").children, function (b) {
    b.classList.toggle("on", b.dataset.s === state);
  });
}

function tick(t) {
  if (!last) last = t;
  const dt = t - last; last = t;
  if (playing) {
    acc += dt;
    const fm = frameMs(state);
    while (acc >= fm) {
      acc -= fm;
      idx = (idx + 1) %% CLIPS[state].frames.length;
      render();
    }
  }
  requestAnimationFrame(tick);
}

(function init() {
  const tabs = document.getElementById("tabs");
  ORDER.forEach(function (s) {
    const b = document.createElement("button");
    b.textContent = s;
    b.dataset.s = s;
    b.onclick = function () { setState(s); };
    tabs.appendChild(b);
  });
  document.getElementById("states").textContent = ORDER.join(" / ");
  if (!ORDER.length) {
    document.getElementById("err").textContent = "这个包一个可用状态都没有。";
    return;
  }
  if (!ORDER.includes("active")) {
    document.getElementById("err").textContent =
        "没有 active：播放时也用 idle 的图（引擎的兜底规则）。";
  }

  document.getElementById("play").onclick = function () {
    playing = !playing;
    this.textContent = playing ? "暂停" : "播放";
    this.classList.toggle("on", playing);
  };

  const r = document.getElementById("bpmr");
  r.oninput = function () {
    bpm = +r.value;
    document.getElementById("bpmv").textContent = bpm + " BPM";
    render();
  };
  document.getElementById("bpmv").textContent = bpm + " BPM";

  document.getElementById("guide").onchange = function () {
    stage.classList.toggle("noguide", !this.checked);
  };

  setState(state);
  requestAnimationFrame(tick);
})();
</script>
"""


def px(v):
    """CSS 里的像素值。整数就不带小数点，免得样式表里一堆 360.0px。"""
    return ("%d" % v) if float(v) == int(float(v)) else ("%.1f" % v)


def main(argv):
    ap = argparse.ArgumentParser(
        description="把 mascot 包渲染成可双击播放的 preview.html")
    ap.add_argument("pack", help="包含 mascot.json 的包目录")
    ap.add_argument("-o", "--out", help="输出路径（默认 <包目录>/preview.html）")
    ap.add_argument("--bpm", type=int, default=128,
                    help="预览用的 BPM，只影响 beats 单位的回放速度（默认 128）")
    ap.add_argument("--zoom", type=float, default=3.0,
                    help="窗口放大倍数，只为好看（默认 3）")
    args = ap.parse_args(argv[1:])

    pack = os.path.abspath(args.pack)
    rep = Report()
    man, canvas, clips, images = load(pack, rep)

    if not clips:
        print("ERROR: 这个包一个可用状态都没有，先跑 validate.py 看哪里错了",
              file=sys.stderr)
        return 1

    out = args.out or os.path.join(pack, "preview.html")
    z = args.zoom

    stage_w = (WINDOW - INSET * 2) * z
    stage_h = (WINDOW - INSET * 2 - BPM_STRIP) * z

    # 画布比与帧比一致时正好贴满；不一致时等比留白，这和引擎的
    # RectanglePlacement::centred 是同一个行为（见 JS 里的 shot()）。
    first = clips.get("active") or clips["idle"]
    pw, ph = first["size"]

    html = HTML % {
        "title": man.get("name") or os.path.basename(pack),
        "name": man.get("name") or os.path.basename(pack),
        "desc": (man.get("description") or "").replace("<", "&lt;"),
        "win": px(WINDOW * z),
        "inset": px(INSET * z),
        "strip": px(BPM_STRIP * z),
        "stage_w": px(stage_w),
        "stage_h": px(stage_h),
        "radius": px(10 * z),
        "bpmsize": px(10.5 * z),
        "guide": "rgba(154,168,192,.85)",
        "cw": canvas[0], "ch": canvas[1],
        "pw": pw, "ph": ph, "scale": pw // canvas[0] if canvas[0] else 1,
        "bpm": args.bpm,
        "idle": IDLE_FALLBACK_SECONDS,
        "clips": json.dumps(clips),
        "images": json.dumps(images),
        "sw": stage_w,
        "sh": stage_h,
        "order": json.dumps([s for s in STATE_ORDER if s in clips]),
    }

    with open(out, "w", encoding="utf-8") as f:
        f.write(html)

    print("preview : %s" % out)
    for s in STATE_ORDER:
        if s in clips:
            c = clips[s]
            print("  %-6s %d 帧  单元 %s %.2f  → %.0f ms/帧"
                  % (s, len(c["frames"]), c["unit"], c["loop"],
                     frame_seconds(c, args.bpm, s) * 1000))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
