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

// 用模块**真跑出来的数据**画卡片贴图（1320×544）
//   scale_lock     : 60 个半音带，宽柱=输出、暗刻度=输入
//   glitch_crush   : 5 段真实输出波形（min/max 包络，不抽点），参数从左到右推满
// ★ 参数必须在 E.init() **之后**设 —— init 会 instanceResetUserInterface，把之前设的全冲掉
//   （第一版三张图全是"默认参数"下的输出，就是因为这个）
import zlib from 'node:zlib';
import fs from 'node:fs';
import path from 'node:path';

const FAUST_DIR = path.resolve(path.dirname(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1')), '..');
// ★ 贴图槽实际是 334×136（2.46:1）⇒ 出图 1320×544（2.43:1）才不会被 cover 裁掉两侧。
//   原先的 1348×272 是 4.96:1，等于左右各丢掉约一半（color_motion 也一样）。
const W = 1320, H = 544;
const SR = 48000;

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
function encodePNG(buf, outPath) {
  const raw = Buffer.alloc((W * 4 + 1) * H);
  for (let y = 0; y < H; y++) {
    raw[y * (W * 4 + 1)] = 0;
    for (let x = 0; x < W; x++) {
      const i = (y * W + x) * 4, o = y * (W * 4 + 1) + 1 + x * 4;
      raw[o] = Math.round(clamp01(buf[i]) * 255);
      raw[o + 1] = Math.round(clamp01(buf[i + 1]) * 255);
      raw[o + 2] = Math.round(clamp01(buf[i + 2]) * 255);
      raw[o + 3] = 255;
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

// ================================================================ scale_lock
async function drawScaleLock(outPath) {
  const M = await makeRunner('scale_lock');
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
async function drawGlitch(outPath) {
  const M = await makeRunner('glitch_crush');
  const buf = newCanvas();
  background(buf, 0.5, 0.5);

  const N = SR * 0.5;
  const inp = new Float32Array(N);
  // ★ 用 55 Hz（低音 E）：220 Hz 时 fold 两次就挤成一团，屏幕上看不出"折"
  for (let n = 0; n < N; ++n) inp[n] = 0.5 * Math.sin(2 * Math.PI * 55 * n / SR);

  const PANELS = 5, pw = W / PANELS;
  for (let p = 0; p < PANELS; ++p) {
    const t = p / (PANELS - 1);
    // ★ 2026-11-08 模块精简到 srr/drive/mix 三个旋钮，这里跟着只扫两个：
    //   原来还扫 bits(16→3)/tone/glitch/level，那几个旋钮已经删了，
    //   makeRunner 按名字设参数，多设一个会直接抛错。
    const out = M.render(inp, {
      bypass: 0, mix: 1,
      srr: 0.80 * t, drive: t * t,   // drive 曲线本身很陡(1+38d)，用平方压头段
    }, 500);
    const seg = out.subarray(out.length - 2000);       // ≈41 ms ≈ 2.2 个 55 Hz 周期

    const x0 = Math.round(p * pw) + 8, x1 = Math.round((p + 1) * pw) - 8;
    const cy = H / 2, ampH = H * 0.42;
    const span = x1 - x0;
    for (let x = x0; x < x1; ++x) {
      // 每列取窗口内 min/max（标准波形画法，不抽点 ⇒ 不出现假尖刺）
      const a = Math.floor((x - x0) / span * seg.length);
      const b = Math.max(a + 1, Math.floor((x + 1 - x0) / span * seg.length));
      let lo = 1e9, hi = -1e9;
      for (let k = a; k < b && k < seg.length; ++k) { const v = seg[k]; if (v < lo) lo = v; if (v > hi) hi = v; }
      if (lo > hi) { lo = hi = seg[Math.min(a, seg.length - 1)]; }
      const yHi = cy - Math.max(-1, Math.min(1, hi)) * ampH;
      const yLo = cy - Math.max(-1, Math.min(1, lo)) * ampH;
      for (let y = Math.min(yHi, yLo); y <= Math.max(yHi, yLo); ++y) {
        const d = Math.abs(y - cy) / ampH;
        put(buf, x, y, 0.02, 0.20 + 0.30 * (1 - d), 0.22 + 0.30 * (1 - d), 0.42);
      }
      put(buf, x, yHi, 0.34, 1.0, 0.92, 0.9);
      put(buf, x, yLo, 0.34, 1.0, 0.92, 0.9);
    }
    hline(buf, x0, x1, cy, 0.55, 0.65, 0.70, 0.22);
    if (p) vline(buf, x0 - 5, Math.round(H * 0.08), H - Math.round(H * 0.08), 0.22, 0.26, 0.30, 0.4);
  }
  encodePNG(buf, outPath);
}

// ================================================================ main
//  spectral_morph 的贴图段已随该模块一起移出仓库（2026-10-24，只保留
//  scale_lock / glitch_crush）。要恢复就把它从
//  Documents/ErraSynth/_recycled_modules_20261024_factory/source/ 拿回来。
const OUT_DIR = `${FAUST_DIR}/out`;
// 可选模块名：`node tools/gen_art.mjs glitch_crush` 只重画一个。
// 不加参数 = 全画。★ 单独重画是为了不碰别人正在改的模块的贴图。
const only = process.argv.slice(2);
const want = n => only.length === 0 || only.includes(n);
if (want('scale_lock')) await drawScaleLock(`${OUT_DIR}/scale_lock/scale_lock.png`);
if (want('glitch_crush')) await drawGlitch(`${OUT_DIR}/glitch_crush/glitch_crush.png`);
