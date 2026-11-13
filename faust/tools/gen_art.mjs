// faust/tools/gen_art.mjs -- 用模块**真跑出来的数据**画卡片贴图（1320×544）
//
// 用法：  cd faust && node tools/gen_art.mjs
//
// 为什么要有这个脚本（而不是手画 PNG）：
//   1. 贴图是入库产物，必须**可复现** —— 这里用定种子 PRNG，没有 Math.random。
//   2. 图上的每根柱子都是模块真跑一遍后测出来的：谱带用 Goertzel 测输出，
//      波形是输出的真实采样（min/max 包络，不抽点）。所以图和模块行为不会各说各话。
//   3. 尺寸必须 ~2.43:1。贴图槽是 334x136（默认窗口），cover 会居中裁切 ——
//      出 1320x544 才不会被裁掉两侧（4.96:1 的 1348x272 会各裁掉约一半）。
//
// 想看某张图是怎么来的，读下方两个 draw* 函数：参数怎么设、素材是什么、量了什么。

// 用模块**真跑出来的数据**画卡片贴图（画布尺寸按模块给，见下方 setCanvasSize）
//   color_machine  : 1320×544 不透明底，60 个半音带，宽柱=输出、暗刻度=输入
//   glitch_crush   : 660×260 **透明**底，一条 55 Hz 正弦从左到右崩坏（8 段真采样）
// ★ 参数必须在 E.init() **之后**设 —— init 会 instanceResetUserInterface，把之前设的全冲掉
//   （第一版三张图全是"默认参数"下的输出，就是因为这个）
import zlib from 'node:zlib';
import fs from 'node:fs';
import path from 'node:path';

const FAUST_DIR = path.resolve(path.dirname(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1')), '..');
// ★ 贴图槽实际是 334×136（2.46:1）⇒ 出图 1320×544（2.43:1）才不会被 cover 裁掉两侧。
//   原先的 1348×272 是 4.96:1，等于左右各丢掉约一半（color_motion 也一样）。
//
// ★ 2026-11-08 起画布尺寸**按模块给**（不是全局常量）：color_machine 仍是
//   1320×544 的不透明底图，glitch_crush 改成 660×260 的**透明**底图。
//   两个 draw* 各自先调 setCanvasSize()，所以只重画一个模块也不会串尺寸。
let W = 1320, H = 544;
const SR = 48000;
function setCanvasSize(w, h) { W = w; H = h; }

// ---------------------------------------------------------------- 画布
function newCanvas() { return new Float32Array(W * H * 4); }
const lerp = (a, b, t) => a + (b - a) * t;
const clamp01 = x => (x < 0 ? 0 : x > 1 ? 1 : x);

function put(buf, x, y, r, g, b, a = 1) {
  x |= 0; y |= 0;
  if (x < 0 || y < 0 || x >= W || y >= H) return;
  const i = (y * W + x) * 4;
  buf[i] = lerp(buf[i], r, a);
  buf[i + 1] = lerp(buf[i + 1], g, a);
  buf[i + 2] = lerp(buf[i + 2], b, a);
  buf[i + 3] = Math.max(buf[i + 3], a);
}
function vline(buf, x, y0, y1, r, g, b, a = 1) {
  const lo = Math.min(y0, y1) | 0, hi = Math.max(y0, y1) | 0;
  for (let y = lo; y <= hi; ++y) put(buf, x, y, r, g, b, a);
}
function hline(buf, x0, x1, y, r, g, b, a = 1) {
  for (let x = x0 | 0; x <= (x1 | 0); ++x) put(buf, x, y, r, g, b, a);
}

// ---------------------------------------------------------------- 真 alpha 合成
//  put() 是"往上盖一个不透明度"的近似（颜色按 a 向目标靠，alpha 取 max）——
//  对**不透明底**的图完全够用，但对透明底的图会把淡笔画染向黑（buf 初值是 0,0,0,0）
//  ⇒ 淡紫色的雾会变成一坨脏灰。下面这套是标准的 over 合成，专给透明底用。
function putA(buf, x, y, c, a = 1) {
  x |= 0; y |= 0;
  if (x < 0 || y < 0 || x >= W || y >= H || a <= 0) return;
  const i = (y * W + x) * 4, da = buf[i + 3], oa = a + da * (1 - a);
  if (oa <= 0) return;
  buf[i]     = (c[0] * a + buf[i]     * da * (1 - a)) / oa;
  buf[i + 1] = (c[1] * a + buf[i + 1] * da * (1 - a)) / oa;
  buf[i + 2] = (c[2] * a + buf[i + 2] * da * (1 - a)) / oa;
  buf[i + 3] = oa;
}
function vlineA(buf, x, y0, y1, c, a = 1) {
  const lo = Math.min(y0, y1) | 0, hi = Math.max(y0, y1) | 0;
  for (let y = lo; y <= hi; ++y) putA(buf, x, y, c, a);
}
function hlineA(buf, x0, x1, y, c, a = 1) {
  for (let x = x0 | 0; x <= (x1 | 0); ++x) putA(buf, x, y, c, a);
}

//  一段采样 → 每列（像素）的 [最小值, 最大值]。
//  标准波形画法：不抽点 ⇒ 不会画出不存在的假尖刺。★ 相邻列必须连线，
//  只画两端会成"虚点"（第一版就是这么废的）。
function columnExtents(y, w) {
  const cols = [];
  for (let c = 0; c < w; ++c) {
    const a = Math.floor(c / w * y.length);
    const b = Math.max(a + 1, Math.floor((c + 1) / w * y.length));
    let lo = 1e9, hi = -1e9;
    for (let k = a; k < b && k < y.length; ++k) { const v = y[k]; if (v < lo) lo = v; if (v > hi) hi = v; }
    if (lo > hi) lo = hi = 0;
    cols.push([lo, hi]);
  }
  return cols;
}

function background(buf, glowX = 0.35, glowY = 0.45) {
  for (let y = 0; y < H; y++) {
    for (let x = 0; x < W; x++) {
      const t = x / W, v = y / H;
      const glow = Math.exp(-Math.pow((t - glowX) * 2.0, 2) - Math.pow((v - glowY) * 1.8, 2)) * 0.30;
      const base = 0.024 - 0.010 * v;
      put(buf, x, y, base + glow * 0.06, base * 1.1 + glow * 0.26, base * 1.7 + glow * 0.30, 1);
    }
  }
}

// ---------------------------------------------------------------- PNG
//  写 buf 里**真实的 alpha**：不透明底的图（color_machine）整幅是 1 ⇒ 仍是 255，
//  透明底的图（glitch_crush）才能透出卡片底色。
function encodePNG(buf, outPath) {
  const raw = Buffer.alloc((W * 4 + 1) * H);
  for (let y = 0; y < H; y++) {
    raw[y * (W * 4 + 1)] = 0;
    for (let x = 0; x < W; x++) {
      const i = (y * W + x) * 4, o = y * (W * 4 + 1) + 1 + x * 4;
      raw[o] = Math.round(clamp01(buf[i]) * 255);
      raw[o + 1] = Math.round(clamp01(buf[i + 1]) * 255);
      raw[o + 2] = Math.round(clamp01(buf[i + 2]) * 255);
      raw[o + 3] = Math.round(clamp01(buf[i + 3]) * 255);
    }
  }
  const crcTable = (() => {
    const t = new Int32Array(256);
    for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; t[n] = c; }
    return t;
  })();
  const crc32 = b => { let c = -1; for (const v of b) c = crcTable[(c ^ v) & 0xff] ^ (c >>> 8); return (c ^ -1) >>> 0; };
  const chunk = (type, data) => {
    const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
    const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
    const c = Buffer.alloc(4); c.writeUInt32BE(crc32(body));
    return Buffer.concat([len, body, c]);
  };
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(W, 0); ihdr.writeUInt32BE(H, 4);
  ihdr[8] = 8; ihdr[9] = 6;
  const png = Buffer.concat([
    Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]),
    chunk('IHDR', ihdr),
    chunk('IDAT', zlib.deflateSync(raw, { level: 9 })),
    chunk('IEND', Buffer.alloc(0)),
  ]);
  fs.writeFileSync(outPath, png);
  console.log(`  -> ${path.basename(outPath)}  ${(png.length / 1024).toFixed(0)} KB`);
}

// ---------------------------------------------------------------- wasm 运行器
const mod = await import('file:///' + FAUST_DIR + '/node_modules/@grame/faustwasm/dist/esm/index.js');
const { instantiateFaustModuleFromFile, LibFaust, FaustCompiler, FaustMonoDspGenerator } = mod;
const libFaust = new LibFaust(
  await instantiateFaustModuleFromFile(FAUST_DIR + '/node_modules/@grame/faustwasm/libfaust-wasm/libfaust-wasm.js')
);

async function makeRunner(name) {
  const src = fs.readFileSync(`${FAUST_DIR}/src/${name}.dsp`, 'utf8');
  const gen = new FaustMonoDspGenerator();
  if (!(await gen.compile(new FaustCompiler(libFaust), name, src, '-I libraries/ -lang wasm-i -single -ftz 0')))
    throw new Error('编译失败 ' + name);
  const meta = JSON.parse(gen.factory.json);
  const flat = [];
  (function w(ns) { for (const n of ns || []) { if (/group$/.test(n.type)) w(n.items); else flat.push(n); } })(meta.ui);
  const params = flat.filter(n => ['hslider', 'vslider', 'nentry', 'checkbox'].includes(n.type));
  const compiled = await WebAssembly.compile(gen.factory.code);
  const envObj = {};
  for (const im of WebAssembly.Module.imports(compiled))
    if (im.module === 'env') envObj[im.name] = Math[im.name.replace(/^_|f$/g, '')] || (() => 0);
  const E = (await WebAssembly.instantiate(compiled, { env: envObj })).exports;

  const BLK = 64, DSP = 0;
  const IN = (Math.ceil(meta.size / 64) + 1) * 64;   // ★ 缓冲区必须在状态区之后
  const OUTB = IN + BLK * 4, PIN = OUTB + BLK * 4, POUT = PIN + 32;
  const dv = new DataView(E.memory.buffer);
  dv.setInt32(PIN, IN, true); dv.setInt32(POUT, OUTB, true);

  return {
    meta,
    // ★ 顺序不能反：先 init（会重置 UI），再写参数
    render(input, paramSet = {}, warmBlocks = 400) {
      E.init(DSP, SR);
      for (const [k, v] of Object.entries(paramSet)) {
        const p = params.find(q => q.label === k);
        if (!p) throw new Error(`${name}: 没有参数 ${k}`);
        E.setParamValue(DSP, p.index, v);
      }
      const total = input.length;
      const blocks = Math.ceil(total / BLK);
      const out = new Float32Array(blocks * BLK);
      for (let b = 0; b < warmBlocks + blocks; ++b) {
        const f = new Float32Array(E.memory.buffer);
        for (let i = 0; i < BLK; ++i) f[IN / 4 + i] = input[((b * BLK + i) % total)] || 0;
        E.compute(DSP, BLK, PIN, POUT);
        if (b >= warmBlocks) {
          const o = new Float32Array(E.memory.buffer);
          out.set(o.subarray(OUTB / 4, OUTB / 4 + BLK), (b - warmBlocks) * BLK);
        }
      }
      return out;
    },
  };
}

// ---------------------------------------------------------------- Goertzel
function goertzelAmp(sig, freq, sr = SR) {
  const w = 2 * Math.PI * freq / sr;
  const c = 2 * Math.cos(w);
  let s1 = 0, s2 = 0;
  for (let i = 0; i < sig.length; ++i) { const s0 = sig[i] + c * s1 - s2; s2 = s1; s1 = s0; }
  const re = s1 - s2 * Math.cos(w), im = s2 * Math.sin(w);
  return Math.hypot(re, im) * 2 / sig.length;
}
const db = a => 20 * Math.log10(Math.max(a, 1e-9));
// ★ 定种子 PRNG：贴图是入库产物，必须可复现 —— 不能用 Math.random()
function makeRng(seed = 0x2545F491) {
  let x = seed >>> 0;
  return () => { x ^= x << 13; x >>>= 0; x ^= x >>> 17; x ^= x << 5; x >>>= 0; return x / 4294967296; };
}
function normalizeDb(vals, range = 42) {
  const mx = Math.max(...vals);
  return vals.map(v => clamp01((v - (mx - range)) / range));
}

// ================================================================ color_machine
async function drawColorMachine(outPath) {
  setCanvasSize(1320, 544);          // 不透明底大图（见文件头）
  const M = await makeRunner('color_machine');
  const B = 60, LO = 65.4064;
  const fc = i => LO * Math.pow(2, i / 12);
  const N = SR * 1.0;

  const inp = new Float32Array(N);
  for (let i = 0; i < B; ++i) {
    const f = fc(i) * Math.pow(2, 40 / 1200);          // 每带偏高 40 音分 ⇒ 能量落在半音塔之间
    const ph = i * 0.618 * 2 * Math.PI;
    for (let n = 0; n < N; ++n) inp[n] += (0.8 / B) * Math.sin(2 * Math.PI * f * n / SR + ph);
  }

  const out = M.render(inp, {
    bypass: 0, scale: 0, key: 0, strength: 0.9,
    mix: 1, air: 0.25, level: 1, smooth: 30,
  });
  const tail = out.subarray(out.length - N);

  const inA = [], outA = [];
  for (let i = 0; i < B; ++i) { inA.push(goertzelAmp(inp, fc(i))); outA.push(goertzelAmp(tail, fc(i))); }
  const hIn = normalizeDb(inA.map(db), 40);
  const hOut = normalizeDb(outA.map(db), 40);

  const buf = newCanvas();
  background(buf);
  const baseY = Math.round(H * 0.905), top = Math.round(H * 0.073);
  const bw = W / B;
  const white = [0, 2, 4, 5, 7, 9, 11];
  const inScale = i => white.includes(i % 12);

  for (let i = 0; i < B; ++i) {
    const cx = Math.round(i * bw + bw / 2);
    const w = Math.max(3, Math.round(bw * 0.30));
    const yOut = Math.round(top + (baseY - top) * (1 - hOut[i]));
    for (let x = cx - w; x <= cx + w; ++x)
      for (let y = yOut; y < baseY; y++) {
        const v = (y - yOut) / Math.max(1, baseY - yOut);
        const fade = 0.30 + 0.70 * v;
        if (inScale(i)) put(buf, x, y, 0.03, 0.52 * fade, 0.52 * fade, 0.9);
        else put(buf, x, y, 0.66 * fade, 0.09, 0.38 * fade, 0.88);
      }
    // 柱顶亮线
    for (let x = cx - w; x <= cx + w; ++x) {
      put(buf, x, yOut, inScale(i) ? 0.30 : 0.95, inScale(i) ? 1.00 : 0.36, inScale(i) ? 0.92 : 0.62, 0.95);
      put(buf, x, yOut + 1, inScale(i) ? 0.14 : 0.62, inScale(i) ? 0.70 : 0.14, inScale(i) ? 0.62 : 0.34, 0.55);
    }
    // 输入电平刻度（暗石板）：在柱顶上方 = 这一带被压了，下方 = 被抬了
    const yIn = Math.round(top + (baseY - top) * (1 - hIn[i]));
    hline(buf, cx - w - 3, cx + w + 3, yIn, 0.56, 0.62, 0.70, 0.65);
  }

  // 底部键盘
  const kw = W / 35;
  let wi = 0;
  for (let i = 0; i < B; ++i) {
    if (inScale(i)) {
      const x0 = Math.round(wi * kw), x1 = Math.round((wi + 1) * kw);
      for (let y = baseY; y < H; y++) {
        const v = (y - baseY) / (H - baseY);
        for (let x = x0; x < x1; ++x) put(buf, x, y, 0.10 + 0.16 * v, 0.11 + 0.18 * v, 0.14 + 0.22 * v, 1);
      }
      vline(buf, x0, baseY, H - 1, 0.30, 0.34, 0.42, 0.7);
      wi++;
    } else {
      const x0 = Math.round(wi * kw - kw * 0.30), x1 = Math.round(wi * kw + kw * 0.30);
      for (let y = baseY; y < baseY + Math.round(H * 0.125); ++y) for (let x = x0; x <= x1; ++x) put(buf, x, y, 0.035, 0.04, 0.055, 1);
    }
  }
  hline(buf, 0, W - 1, baseY, 0.28, 0.32, 0.40, 0.6);

  encodePNG(buf, outPath);
  console.log(`     带高均值 输入 ${(hIn.reduce((a, b) => a + b, 0) / B).toFixed(3)} → 输出 ${(hOut.reduce((a, b) => a + b, 0) / B).toFixed(3)}`);
}

// ================================================================ glitch_crush
//  660×260（= 贴图槽 2×）、**透明底**、紫系。一条 55 Hz 正弦从左到右逐渐崩坏：
//  8 段参数从左推到右，段内是模块真跑出来的采样 —— 左边干净、右边碎成织体。
//
//  ★ 为什么要透明底 + 换颜色（2026-11-08，erra「外观不好看」）：
//    旧版是 1320×544 的**不透明深底**（#070A0E）+ 青绿 #56FDE9 亮线。而卡片
//    底色是浅色（实测 #D9E3F4 / 浅皮肤）⇒ 那块图在卡上就是一个黑洞 + 硬边，
//    青绿在浅底上又几乎没有对比。所以底色透明（让图落在卡上）、笔画改深紫
//    （#6D1B87），青绿只留三根小刻度做 accent。
//  ★ 尺寸按**显示尺寸的 2×**：槽宽 = 0.465 × 内容宽（默认窗口 ≈479px）⇒ 660 宽
//    下 1px 笔画落到屏上是 0.73px，仍留得住；旧版 1320 宽是 4× 缩，细线会被
//    2×2 平均削掉大半、且掉哪些像素取决于窗口宽度 —— 那才是"脏"的来源。
async function drawGlitch(outPath) {
  setCanvasSize(660, 260);
  const M = await makeRunner('glitch_crush');
  const buf = newCanvas();                     // 全透明：不画背景

  const BANDS = 8, SEG = 1536;                 // 1536 样本 ≈ 32 ms ≈ 1.76 个 55 Hz 周期
  const total = BANDS * SEG;
  const sine = new Float32Array(total);
  for (let n = 0; n < total; ++n) sine[n] = 0.5 * Math.sin(2 * Math.PI * 55 * n / SR);

  const bands = [];
  for (let i = 0; i < BANDS; ++i) {
    const t = i / (BANDS - 1);
    // ★ 模块只有 srr/drive/mix 三个旋钮；makeRunner 按名字设值，多设一个直接抛错。
    // ★ drive 只推到 0.12：折叠增益是 1+38·d ⇒ d=0.35 时 0.5 幅度的输入已经折
    //   进 ±1 满幅，右半段会变成一片实心栅栏（试过 0.35/0.55/0.95，越推越糊）。
    //   0.12 下右端是"密但有结构"的台阶，而不是一堵墙 —— 这是这张图的信息量所在。
    bands.push({
      t,
      y: M.render(sine.subarray(i * SEG, (i + 1) * SEG),
                  // drive 推迟到后半段才起：gain=1+38·d ⇒ d=0.034 就把 0.5 幅度的
                  // 输入折进 ±1 满幅，前段一起折的话整幅图会从第 3 段起顶满格。
                  { mix: 1, srr: 0.88 * Math.pow(t, 0.70), drive: 0.12 * Math.pow(Math.max(0, (t - 0.45) / 0.55), 1.3) }),
    });
  }

  const INK   = [0.427, 0.106, 0.529];         // #6D1B87 深紫：浅底上够黑、深底上仍在
  const TEAL  = [0.055, 0.478, 0.518];         // #0E7A84 只做点缀（浅底上亮青绿看不见）

  const bandW = W / BANDS, mid = H / 2, amp = Math.round(H * 0.34);
  // 中线：淡到只是"有根轴"，不抢包络
  hlineA(buf, 0, W - 1, Math.round(mid), INK, 0.16);

  for (let i = 0; i < BANDS; ++i) {
    const bw = Math.round(bandW), x0 = Math.round(i * bandW);
    const cols = columnExtents(bands[i].y, bw);
    const t = i / (BANDS - 1);
    // 右端越密，缩到 1× 时 2×2 平均越容易把整段提亮成一片浅雾 ⇒ 亮度随 t 递减
    const glow = 0.95 - 0.30 * t;
    let prev = null;
    for (let c = 0; c < cols.length; ++c) {
      const x = x0 + c, [lo, hi] = cols[c];
      const yHi = mid - Math.max(-1, Math.min(1, hi)) * amp;
      const yLo = mid - Math.max(-1, Math.min(1, lo)) * amp;
      const a = Math.min(yHi, yLo), b = Math.max(yHi, yLo);
      // ② 本列的极值区间画实（只画两端会成"虚点"）
      vlineA(buf, x, a, b, INK, glow);
      vlineA(buf, x + 1, a, b, INK, glow * 0.72);   // 2px：0.73 缩后仍是一根实线
      // ③ 与上一列相连：陡坡（陡到一列跨几十像素）不断开
      if (prev) vlineA(buf, x, Math.min(prev[0], a), Math.max(prev[1], b), INK, glow * 0.55);
      prev = [a, b];
    }
  }

  // 右下角三根青绿刻度：跟卡片的 accent 呼应，面积占比极小
  for (let k = 0; k < 3; ++k)
    vlineA(buf, W - 16 + k * 5, H - 18, H - 9, TEAL, 0.85);

  encodePNG(buf, outPath);
}

// ================================================================ main
//  spectral_morph 的贴图段已随该模块一起移出仓库（2026-10-24，只保留
//  color_machine / glitch_crush）。要恢复就把它从
//  Documents/ErraSynth/_recycled_modules_20261024_factory/source/ 拿回来。
const OUT_DIR = `${FAUST_DIR}/out`;
// 可选模块名：`node tools/gen_art.mjs glitch_crush` 只重画一个。
// 不加参数 = 全画。★ 单独重画是为了不碰别人正在改的模块的贴图。
const only = process.argv.slice(2);
const want = n => only.length === 0 || only.includes(n);
if (want('color_machine')) await drawColorMachine(`${OUT_DIR}/color_machine/color_machine.png`);
if (want('glitch_crush')) await drawGlitch(`${OUT_DIR}/glitch_crush/glitch_crush.png`);
