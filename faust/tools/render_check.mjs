#!/usr/bin/env node
// ============================================================================
// faust/tools/render_check.mjs —— 模块离线体检器（不需要 ErraSynth 宿主）
//
// 为什么要有它：
//   `node build.mjs --check` 只检查导入符号和产物是否存在，
//   不证明"行为**对**"。这个脚本用 @grame/faustwasm 的**离线处理器**在 node 里
//   真跑音频，于是下面这些在提交前就能自动判掉：
//     · 到底出不出声（编译通过但静音的模块很常见）
//     · 有没有削顶（谐振器组/高增益失真的头号事故）
//     · bypass 是不是**真直通**（写成 x*(1-bypass) 丢掉 +x*bypass 就是静音）
//     · mix=0 是不是全干、level=0 是不是静音
//
// 用法（任意工作目录；脚本自己切到 faust/）：
//   node tools/render_check.mjs color_machine
//   node tools/render_check.mjs color_machine --sine 523.25 --secs 6
//   node tools/render_check.mjs glitch_crush --param drive=12 --wav /tmp/a.wav
//   node tools/render_check.mjs --all
//
// 退出码：0 = 全通过；1 = 至少一项 FAIL（可以直接当闸门挂进 CI）。
//
// ★ 头号测量教训（2026-10-07，为此查了半天"假故障"）：
//   噪声激励必须用**好 RNG**。JS 的 `seed*1103515245` 是 float64 乘法，乘积约
//   2^61 ≫ 2^53，低位全是舍入垃圾 ⇒ 序列退化成短周期 ⇒ 频谱从"白"变成**线谱**，
//   再用单点 Goertzel 读窄带输出就等于抽签，会报出"某个频点永远 100%"这种假故障。
//   这里用 mulberry32（32 位整数运算，无精度问题）。
//   窄带响应（滤波器组/谐振器组）请另外用 `--sine <hz>` 逐频纯正弦交叉验证，
//   见 skill `wasm-dsp-module-host` §5.3。
// ============================================================================

import { readFileSync, writeFileSync, mkdirSync, existsSync, readdirSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const FAUST_DIR = path.resolve(__dirname, '..');
const SRC_DIR = process.env.ERRA_FAUST_JOB || path.join(FAUST_DIR, 'src');

// 与 build.mjs 完全一致：同一套编译参数，体检的就是将要发布的那个形态
const ARGS = '-I libraries/ -lang wasm-i -single -ftz 0';

const SR = 48000;
const BLOCK = 512;

// ---------------------------------------------------------------------------
// argv
// ---------------------------------------------------------------------------
const argv = process.argv.slice(2);
const opts = { names: [], params: {}, sine: null, secs: 4, wav: null, all: false };
for (let i = 0; i < argv.length; ++i) {
  const a = argv[i];
  if (a === '--all') opts.all = true;
  else if (a === '--sine') opts.sine = parseFloat(argv[++i]);
  else if (a === '--secs') opts.secs = parseFloat(argv[++i]);
  else if (a === '--wav') opts.wav = argv[++i];
  else if (a === '--param') {
    const kv = argv[++i] ?? '';
    const eq = kv.indexOf('=');
    if (eq < 0) { console.error(`--param 需要 k=v 形式，收到 "${kv}"`); process.exit(2); }
    opts.params[kv.slice(0, eq)] = parseFloat(kv.slice(eq + 1));
  } else if (a.startsWith('--')) { console.error(`未知参数 ${a}`); process.exit(2); }
  else opts.names.push(a);
}

if (opts.all) {
  opts.names = readdirSync(SRC_DIR).filter(f => f.endsWith('.dsp')).map(f => path.basename(f, '.dsp')).sort();
}
if (opts.names.length === 0) {
  console.error('用法: node tools/render_check.mjs <模块名> [--all] [--sine hz] [--secs n] [--param k=v] [--wav path]');
  process.exit(2);
}

// ---------------------------------------------------------------------------
// DSP 小工具
// ---------------------------------------------------------------------------
const rms = b => { let s = 0; for (let i = 0; i < b.length; ++i) s += b[i] * b[i]; return Math.sqrt(s / b.length); };
const peak = b => { let m = 0; for (let i = 0; i < b.length; ++i) { const a = Math.abs(b[i]); if (a > m) m = a; } return m; };
const dc = b => { let s = 0; for (let i = 0; i < b.length; ++i) s += b[i]; return s / b.length; };
const maxDiff = (a, b) => { let m = 0; for (let i = 0; i < a.length; ++i) { const d = Math.abs(a[i] - b[i]); if (d > m) m = d; } return m; };

// mulberry32 —— 32 位整数运算，无 float64 精度退化（见文件头教训）
function makeRnd(seed) {
  let s = seed >>> 0;
  return function () {
    s = (s + 0x6D2B79F5) >>> 0;
    let t = Math.imul(s ^ (s >>> 15), 1 | s);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 2147483648 - 1;   // -1..1
  };
}

// Paul Kellet 粉红噪声近似（-3 dB/oct）——比白噪声更接近真实音乐/bass 频谱
function pinkNoise(n, seed = 20261007) {
  const rnd = makeRnd(seed);
  const out = new Float32Array(n);
  let b0 = 0, b1 = 0, b2 = 0;
  for (let i = 0; i < n; ++i) {
    const w = rnd();
    b0 = 0.99765 * b0 + w * 0.0990460;
    b1 = 0.96300 * b1 + w * 0.2965164;
    b2 = 0.57000 * b2 + w * 1.0526913;
    out[i] = (b0 + b1 + b2 + w * 0.1848) * 0.08;        // 峰值约 0.6，远离削顶
  }
  // 去均值：Paul Kellet 的近似对 DC 增益很大（≈4.2），白噪声的有限样本均值会被
  // 放大成可观的直流。带 DC 的激励会让"输出直流"读数失真（低通/失真会把它按增益放大），
  // 于是误报成"模块有直流问题"。先去均值，输出直流才反映模块自己干的事。
  let m = 0;
  for (let i = 0; i < n; ++i) m += out[i];
  m /= n;
  for (let i = 0; i < n; ++i) out[i] -= m;
  return out;
}

function sine(n, hz, amp = 0.25) {
  const out = new Float32Array(n);
  const w = 2 * Math.PI * hz / SR;
  for (let i = 0; i < n; ++i) out[i] = amp * Math.sin(w * i);
  return out;
}

function writeWav(file, buf, sr) {
  const n = buf.length, bytes = n * 2;
  const ab = new ArrayBuffer(44 + bytes), dv = new DataView(ab);
  const ws = (o, s) => { for (let i = 0; i < s.length; ++i) dv.setUint8(o + i, s.charCodeAt(i)); };
  ws(0, 'RIFF'); dv.setUint32(4, 36 + bytes, true); ws(8, 'WAVE'); ws(12, 'fmt ');
  dv.setUint32(16, 16, true); dv.setUint16(20, 1, true); dv.setUint16(22, 1, true);
  dv.setUint32(24, sr, true); dv.setUint32(28, sr * 2, true); dv.setUint16(32, 2, true); dv.setUint16(34, 16, true);
  ws(36, 'data'); dv.setUint32(40, bytes, true);
  for (let i = 0; i < n; ++i) { const v = Math.max(-1, Math.min(1, buf[i])); dv.setInt16(44 + i * 2, Math.round(v * 32767), true); }
  mkdirSync(path.dirname(path.resolve(file)), { recursive: true });
  writeFileSync(file, Buffer.from(ab));
}

// ---------------------------------------------------------------------------
// faustwasm 初始化
// ---------------------------------------------------------------------------
const esmEntry = path.join(FAUST_DIR, 'node_modules/@grame/faustwasm/dist/esm/index.js');
if (!existsSync(esmEntry)) {
  console.error(`[FAIL] 找不到 faustwasm：${esmEntry}`);
  console.error('       先装依赖： cd faust && npm install');
  process.exit(1);
}
const { instantiateFaustModuleFromFile, LibFaust, FaustCompiler, FaustMonoDspGenerator } =
  await import(pathToFileURL(esmEntry).href);

const wasmJs = path.join(FAUST_DIR, 'node_modules/@grame/faustwasm/libfaust-wasm/libfaust-wasm.js');
const libFaust = new LibFaust(await instantiateFaustModuleFromFile(wasmJs));
const compiler = new FaustCompiler(libFaust);

// ---------------------------------------------------------------------------
// 一个模块的体检
// ---------------------------------------------------------------------------
async function inspect(name) {
  const dspPath = path.join(SRC_DIR, name + '.dsp');
  if (!existsSync(dspPath)) { console.error(`[FAIL] ${name}: 找不到 ${path.relative(FAUST_DIR, dspPath)}`); return false; }

  const src = readFileSync(dspPath, 'utf8');
  const gen = new FaustMonoDspGenerator();
  if (!(await gen.compile(compiler, name, src, ARGS))) { console.error(`\n[FAIL] ${name}: Faust 编译失败`); return false; }

  const meta = JSON.parse(gen.factory.json);
  const wasmBytes = gen.factory.code.length;

  // ui 树摊平成参数表（vgroup/hgroup/tgroup 是分组）
  const flat = [];
  (function walk(nodes) { for (const n of nodes || []) { if (/group$/.test(n.type)) walk(n.items); else flat.push(n); } })(meta.ui);
  const adjustable = flat.filter(n => ['hslider', 'vslider', 'nentry', 'checkbox', 'button'].includes(n.type));
  const labels = adjustable.map(a => a.label || a.shortname || a.address).filter(Boolean);

  const newProc = async () => {
    const p = await gen.createOfflineProcessor(SR, BLOCK);
    // ★ getParams() 返回**路径字符串数组**（如 "/ColorResonator/bypass"），不是对象
    p.__paths = p.getParams().map(String);
    return p;
  };
  const findParam = (p, key) => p.__paths.find(s => s.endsWith('/' + key)) || null;
  const setAll = (p, obj) => {
    for (const [k, v] of Object.entries(obj)) {
      const full = findParam(p, k);
      if (!full) throw new Error(`${name}: 找不到参数 "${k}"（有：${p.__paths.join(', ')}）`);
      p.setParamValue(full, v);
    }
  };
  const render = (p, input, n) => {
    const chans = Math.max(1, meta.inputs);          // 1/1 或 2/2
    const ins = Array.from({ length: chans }, () => input);
    const res = p.render(ins, n);
    const channels = Array.isArray(res) ? res : [res];
    if (channels.length !== meta.outputs || channels.length !== meta.inputs || ![1,2].includes(channels.length))
      throw Error(name + ': expected 1/1 or 2/2 audio');
    for (const [i, samples] of channels.entries()) {
      if (samples.length !== n || !samples.every(Number.isFinite))
        throw Error(name + ': invalid output on channel ' + (i+1));
    }
    return channels;
  };

  console.log(`\n== ${name} ==`);
  console.log(`   形态      in/out ${meta.inputs}/${meta.outputs} · 参数 ${adjustable.length} · state ${meta.size} B · wasm ${wasmBytes} B`);
  console.log(`   参数      ${labels.join(', ') || '(无)'}`);
  if (adjustable.length > 8) {
    console.log(`   ⚠ 参数 ${adjustable.length} 个 > 8：宿主每个模块位只有 8 个调制槽（user_mod_<k>_param_1..8），`);
    console.log(`     第 9 个起不能被调制（旋钮本身仍可用）。若要靠调制出音色，请压到 ≤ 8 个。`);
  }

  const N = Math.max(BLOCK * 4, Math.round(SR * opts.secs));
  let pass = 0, fail = 0;
  const judge = (ok, text) => { ok ? ++pass : ++fail; console.log(`   ${ok ? '✓' : '✗'} ${text}`); };

  // ---- 1. 出声 ----
  const input = opts.sine ? sine(N, opts.sine) : pinkNoise(N);
  const src_desc = opts.sine ? `正弦 ${opts.sine} Hz` : '粉噪';
  let y;
  {
    const p = await newProc();
    setAll(p, opts.params);
    const channels = render(p, input, N);
    y = channels[0];  // RMS, DC and the optional mono WAV use the left channel.
    const maxPeak = Math.max(...channels.map(peak));
    const tail = y.subarray(N >> 1);                 // 后半段避开起始瞬态
    const tailIn = input.subarray(N >> 1);            // ★ 2026-11-15 修：这一行原来也写 rms(tail)，
    //   于是 "in rms" 和 "out rms" 永远打印同一个数，电平增益无从判断（lofi_tape 就是这样发现的）。
    console.log(`   出声(${src_desc})  in rms ${rms(tailIn).toFixed(4)} / peak ${peak(input).toFixed(4)}` +
      `  →  out rms ${rms(tail).toFixed(4)} / peak ${peak(y).toFixed(4)}`);
    judge(maxPeak > 1e-4, `出声：peak ${maxPeak.toExponential(2)} > 1e-4`);
    judge(maxPeak <= 1.0001, `不削顶：peak ${maxPeak.toFixed(4)} ≤ 1.0`);
    // 直流只提示不判死：失真类模块把输入的低频残余按增益放大是正常的，拿它当 FAIL
    // 会像"劣质 RNG + 单点 Goertzel"一样制造假故障。
    // ★ 用**整段**均值，不用后半段 —— 粉噪的低频能量很强，半段均值会有可观的统计偏移
    //   （实测能到 5e-3，比它想证明的直流还大），整段去均值后 in 才真正接近 0。
    const dIn = dc(input), dOut = dc(y);
    const dcWarn = Math.abs(dOut) > 5e-3;
    console.log(`   ${dcWarn ? '⚠' : '·'} 直流（整段均值）：in ${dIn.toExponential(1)} → out ${dOut.toExponential(1)}` +
      (dcWarn ? '   ← 偏高；零输入下若仍偏高才是真问题（非对称非线性 / 状态漂移）' : ''));
  }

  // ---- 2. bypass 真直通（仅当模块声明了 bypass）----
  {
    const pb = await newProc();
    if (findParam(pb, 'bypass')) {
      setAll(pb, { ...opts.params, bypass: 1 });
      const yb = render(pb, input, N);
      const d = Math.max(...yb.map(ch => maxDiff(ch, input)));
      judge(d === 0 || d < 1e-6, `bypass=1 真直通：max|out-in| = ${d.toExponential(2)}`);
    } else {
      console.log('   · 跳过 bypass（模块没声明该参数）');
    }
  }

  // ---- 3. mix=0 全干 / level=0 静音（仅当模块声明了这些参数）----
  {
    const pm = await newProc();
    if (findParam(pm, 'mix')) {
      setAll(pm, { ...opts.params, mix: 0 });
      const ym = render(pm, input, N);
      const d = Math.max(...ym.map(ch => maxDiff(ch, input)));
      judge(d < 1e-6, `mix=0 全干：max|out-in| = ${d.toExponential(2)}`);
    }
    const pl = await newProc();
    if (findParam(pl, 'level')) {
      setAll(pl, { ...opts.params, level: 0 });
      const yl = render(pl, input, N);
      const levelPeak = Math.max(...yl.map(peak));
      judge(levelPeak < 1e-6, `level=0 静音：peak = ${levelPeak.toExponential(2)}`);
    }
    if (!findParam(pm, 'mix') && !findParam(pl, 'level')) console.log('   · 跳过 mix/level（模块没声明）');
  }

  // ---- 4. wav 导出（单个目标时）----
  if (opts.wav && opts.names.length === 1) {
    const dry = path.join(path.dirname(opts.wav), path.basename(opts.wav, path.extname(opts.wav)) + '_dry.wav');
    writeWav(dry, input, SR);
    writeWav(opts.wav, y, SR);
    console.log(`   → ${opts.wav}（干声参照 ${dry}）`);
  }

  console.log(`   ${fail === 0 ? 'PASS' : 'FAIL'}  (${pass}/${pass + fail})`);
  return fail === 0;
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
console.log(`宿主白名单以外的数学符号由 build.mjs 负责；这里只测**行为**。`);
console.log(`渲染 ${SR} Hz / block ${BLOCK} / ${opts.secs}s${opts.sine ? ` / 正弦 ${opts.sine} Hz` : ' / 粉噪'}`);

let allOk = true;
for (const n of opts.names) allOk = (await inspect(n)) && allOk;

console.log(`\n=== ${opts.names.length} 个模块，${allOk ? '全部 PASS' : '有 FAIL'} ===`);
process.exit(allOk ? 0 : 1);
