// ============================================================================
// faust/build.mjs -- .dsp 源码 -> ErraSynth 模块（.wasm + .json）
//
// 用法：
//   node build.mjs                  编译 src/ 下全部 .dsp -> out/<名字>/
//   node build.mjs src/x.dsp        只编译一个（产物仍落 out/<名字>/）
//   node build.mjs --check          只校验 out/ 里已有产物，不重新编译
//
// 为什么要有这个脚本，而不是"手工跑一条命令"：
//   1. 模块能不能被宿主加载，在**编译期就能知道**。Faust 的 wasm 后端会把一部分
//      数学函数留给宿主实现（env._tanhf 之类），宿主的白名单在
//      Source/usermod/libm_shim.h。这个脚本把白名单**从那个头文件里读出来**，
//      编译后立刻扫 import 段 —— 撞上白名单外的符号就报错退出。
//      硬编码一份白名单在这里会漂移，所以不硬编码。
//   2. 产物要进 git（装机/发布不该要求用户机器上有 node）。批量 + 可复现是前提。
//
// 依赖：@grame/faustwasm（纯 wasm 的 Faust 编译器，不需要系统装 faust）。
// ============================================================================

import { readFileSync, writeFileSync, existsSync, mkdirSync, readdirSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname   = path.dirname(fileURLToPath(import.meta.url));
const SRC_DIR     = path.join(__dirname, 'src');
const OUT_DIR     = path.join(process.env.ERRA_FAUST_JOB || __dirname, 'out');
const SHIM_PATH   = path.join(__dirname, '..', 'Source', 'usermod', 'libm_shim.h');

// ---------------------------------------------------------------------------
// 宿主白名单：直接解析 libm_shim.h，不抄第二份
//
//   ERRA_LIBM_U(sin)   ->  wasm import 名 "_sinf"
//   kEnvLibmUnsupported 里的 "_ldexpf" 等是"认识但故意不注册"（签名含 int/指针）
// ---------------------------------------------------------------------------
function loadHostWhitelist() {
  if (!existsSync(SHIM_PATH)) {
    console.error(`[FAIL] 找不到宿主白名单: ${SHIM_PATH}`);
    console.error('       这个文件是模块能否被加载的判据，缺了就不该继续。');
    process.exit(1);
  }
  const src = readFileSync(SHIM_PATH, 'utf8');

  const known = new Set();
  for (const m of src.matchAll(/ERRA_LIBM_[UBT]\(\s*(\w+)\s*\)/g)) known.add('_' + m[1] + 'f');

  const unsupported = new Set();
  // 要捕获组：写成 (?:_\w+) 的话 m[1] 是 undefined，整个 Set 会塌成 {undefined}
  for (const m of src.matchAll(/"(_\w+)"/g)) unsupported.add(m[1]);
  // 注册表里的符号不该同时出现在 unsupported 里
  for (const s of known) unsupported.delete(s);

  if (known.size === 0) {
    console.error('[FAIL] 从 libm_shim.h 解析出 0 个白名单符号 —— 解析规则和头文件格式对不上了。');
    process.exit(1);
  }
  return { known, unsupported };
}

// ---------------------------------------------------------------------------
// wasm 段解析：只取 import 段（不引依赖）
// ---------------------------------------------------------------------------
function scanImports(code) {
  const u8  = code instanceof Uint8Array ? code : new Uint8Array(code);
  const buf = Buffer.from(u8.buffer, u8.byteOffset, u8.byteLength);
  let p = 8;                                     // skip magic + version
  const out = [];
  const rd = () => {                             // LEB128
    let r = 0, s = 0, b;
    do { b = buf[p++]; r |= (b & 0x7f) << s; s += 7; } while (b & 0x80);
    return r >>> 0;
  };
  const str = () => { const n = rd(); const v = buf.toString('utf8', p, p + n); p += n; return v; };
  while (p < buf.length) {
    const id = buf[p++];
    const size = rd();
    const end = p + size;
    if (id === 2) {                              // import section
      const cnt = rd();
      for (let i = 0; i < cnt; ++i) {
        const mod = str(), name = str(), k = buf[p++];
        const kind = k === 0 ? 'func' : k === 1 ? 'table' : k === 2 ? 'memory' : 'global';
        if (k === 0) rd();
        else if (k === 1) { buf[p++]; const lim = rd(); rd(); if (lim & 1) rd(); }
        else if (k === 2) { const lim = rd(); rd(); if (lim & 1) rd(); }
        else { buf[p++]; buf[p++]; }
        out.push({ mod, name, kind });
      }
    }
    p = end;
  }
  return out;
}

// ---------------------------------------------------------------------------
// 校验一组 import 是否宿主能满足
// ---------------------------------------------------------------------------
function checkImports(imports, { known, unsupported }) {
  const problems = [];
  for (const im of imports) {
    if (im.mod !== 'env') continue;              // 只对 env.* 负责
    if (im.kind !== 'func') continue;
    if (known.has(im.name)) continue;
    problems.push(unsupported.has(im.name)
      ? { sym: im.name, why: '已知但故意不注册（签名含 int/指针，wasm 侧不匹配）' }
      : { sym: im.name, why: '白名单外' });
  }
  return problems;
}

// ---------------------------------------------------------------------------
// 编译一个 .dsp
// ---------------------------------------------------------------------------
// -lang wasm-i : wasm 二进制 + JSON 元数据（宿主用的就是这个格式）
// -single      : 单实例（$dsp=0 约定）
// -ftz 0       : 保留 denormal，避免极小信号下行为异常
const FAUST_ARGS = '-I libraries/ -lang wasm-i -single -ftz 0';

// ---------------------------------------------------------------------------
// 显示名覆盖：模块 id 是合法标识符，卡片上想印的东西不一定是
//
//   模块 id 有两个地方要用它：产物目录/文件名，以及 `declare name` 决定的参数
//   地址前缀（/ColorMachine/pc01）。两处都必须是**无空格**的标识符，否则宿主里
//   会出现 "/Color Machine/pc01" 这种地址。
//
//   但卡片标题读的是 json 根部的 `name`（Source/usermod/user_module_host.cpp
//   的 `root.strOr("name","")`，UserModulesPage.h 再拿它当标题）。所以显示名
//   在编译之后覆写一次就够，地址一个字符都不动。
//
//   ★ 写在脚本里而不是手改 json：手改的版本会在下一次 build 被 libfaust 产出的
//     原始 json 覆盖掉，而且"生成物与脚本不一致"是这里最难查的一类问题。
const DISPLAY_NAMES = {
  color_machine: 'Color Machine',
};

function applyDisplayName(meta, dspName) {
  const display = DISPLAY_NAMES[dspName];
  if (!display) return;
  meta.name = display;
  // vgroup 的 label 也是从 declare name 来的（"ColorMachine" —— 和文件基名
  // "color_machine" 大小写/下划线都不一样），所以按"去掉非字母数字再小写"比，
  // 不按字符串相等比。宿主不读这个 label，改它只是让 json 里看到的和卡片一致。
  const key = s => String(s || '').replace(/[^A-Za-z0-9]/g, '').toLowerCase();
  for (const n of meta.ui || [])
    if (n && n.type === 'vgroup' && key(n.label) === key(dspName)) n.label = display;
}


function moduleNameFor(dspPath) {
  // Faust 里的模块名会变成参数地址前缀（/name/param），必须是合法标识符
  return path.basename(dspPath, path.extname(dspPath))
    .replace(/[^A-Za-z0-9_]/g, '_')
    .replace(/^([0-9])/, '_$1');
}

async function buildOne(compiler, gen, dspPath, { known, unsupported }, { quiet = false } = {}) {
  const dspName = moduleNameFor(dspPath);
  const source  = readFileSync(dspPath, 'utf8');

  const t0 = performance.now();
  const ok = await gen.compile(compiler, dspName, source, FAUST_ARGS);
  const ms = performance.now() - t0;

  if (!ok) {
    console.error(`\n[FAIL] ${path.relative(__dirname, dspPath)} —— Faust 编译失败`);
    return { name: dspName, ok: false };
  }

  const code     = gen.factory.code;
  const jsonText = gen.factory.json;
  const meta     = JSON.parse(jsonText);
  if (![1, 2].includes(meta.inputs) || meta.inputs !== meta.outputs) {
    console.error(`[FAIL] ${dspName}: got ${meta.inputs} in / ${meta.outputs} out. ErraSynth effects require 1/1 or 2/2.`);
    return { name: dspName, ok: false };
  }

  // 显示名在这里覆写（见 DISPLAY_NAMES）。改的是 meta 而不是 jsonText，
  // 所以落盘的那份 json 必须由 meta 重新序列化 —— 直接写 jsonText 等于白改。
  applyDisplayName(meta, dspName);

  // 参数表（vgroup/hgroup/tgroup 是分组，递归摊平）
  const flat = [];
  (function walk(nodes) {
    for (const n of nodes || []) {
      if (n.type === 'vgroup' || n.type === 'hgroup' || n.type === 'tgroup') walk(n.items);
      else flat.push(n);
    }
  })(meta.ui);
  const adjustable = flat.filter(n =>
    ['hslider', 'vslider', 'nentry', 'checkbox', 'button'].includes(n.type));

  const imports  = scanImports(code);
  const problems = checkImports(imports, { known, unsupported });

  if (!quiet) {
    console.log(`\n== ${dspName} ==`);
    console.log(`   ${ms.toFixed(0)} ms · wasm ${code.length} B · state ${meta.size} B · ` +
                `in/out ${meta.inputs}/${meta.outputs} · 参数 ${adjustable.length}`);
    console.log(`   ${adjustable.map(a => a.label || a.type).join(', ') || '(无)'}`);
    if (imports.length) {
      const list = imports.map(i => `${i.mod}.${i.name}`).join(' ');
      console.log(`   imports(${imports.length}): ${list}`);
    } else {
      console.log('   imports: 无（不依赖宿主 libm）');
    }
  }

  if (problems.length) {
    console.error(`\n[FAIL] ${dspName} 用到宿主白名单外的符号，ErraSynth 会 fail-loud 拒绝加载：`);
    for (const p of problems) console.error(`       - ${p.sym}   (${p.why})`);
    console.error('       要么改 .dsp 不用这个函数，要么把它加进 Source/usermod/libm_shim.h');
    console.error('       （加之前先确认签名是纯 f32 —— 带 int/指针的不能注册）。');
    return { name: dspName, ok: false };
  }

  // One folder per module, named after it - the layout the host scans.  The
  // .json and the .png live beside the .wasm here and end up beside it in the
  // install tree, so a module is a thing you can copy in one drag.
  const modDir = path.join(OUT_DIR, dspName);
  if (!existsSync(modDir)) mkdirSync(modDir, { recursive: true });
  writeFileSync(path.join(modDir, dspName + '.wasm'), code);
  writeFileSync(path.join(modDir, dspName + '.json'), JSON.stringify(meta));
  if (!quiet && !process.env.ERRA_FAUST_JOB) console.log(`   -> out/${dspName}/${dspName}.wasm + .json`);

  return { name: dspName, ok: true, bytes: code.length, params: adjustable.length };
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
const argv      = process.argv.slice(2);
const checkOnly = argv.includes('--check');
const explicit  = argv.filter(a => !a.startsWith('--'));

const { known, unsupported } = loadHostWhitelist();
console.log(`宿主白名单: ${known.size} 个符号（+${unsupported.size} 个已知但不支持）`);

let targets;
if (explicit.length) {
  targets = explicit.map(p => path.resolve(p));
} else {
  if (!existsSync(SRC_DIR)) {
    console.error(`[FAIL] 没有源目录: ${SRC_DIR}`);
    process.exit(1);
  }
  targets = readdirSync(SRC_DIR).filter(f => f.endsWith('.dsp')).sort()
    .map(f => path.join(SRC_DIR, f));
}
if (targets.length === 0) {
  console.error(`[FAIL] 没有 .dsp 可编译（源目录 ${SRC_DIR}）`);
  process.exit(1);
}

for (const t of targets) {
  if (!existsSync(t)) {
    console.error(`[FAIL] 找不到输入文件: ${t}`);
    process.exit(1);
  }
}

// --check 模式：校验 out/ 里已有产物，不重新编译（给 CI / 装机前用）
if (checkOnly) {
  let bad = 0;
  for (const t of targets) {
    const name  = moduleNameFor(t);
    const wasmP = path.join(OUT_DIR, name, name + '.wasm');
    const jsonP = path.join(OUT_DIR, name, name + '.json');
    const missing = [!existsSync(wasmP) && 'wasm', !existsSync(jsonP) && 'json'].filter(Boolean);
    if (missing.length) {
      console.error(`[FAIL] ${name}: out/${name}/ 里缺 ${missing.join(' + ')} —— 先跑 node build.mjs`);
      bad = 1;
      continue;
    }
    const problems = checkImports(scanImports(readFileSync(wasmP)), { known, unsupported });
    if (problems.length) {
      console.error(`[FAIL] ${name}: ${problems.map(p => p.sym).join(', ')}`);
      bad = 1;
    } else {
      console.log(`[ OK ] ${name}`);
    }
  }
  process.exit(bad);
}

const mod = await import('@grame/faustwasm/dist/esm/index.js');
const { instantiateFaustModuleFromFile, LibFaust, FaustCompiler, FaustMonoDspGenerator } = mod;

const wasmJs = path.join(__dirname, 'node_modules', '@grame', 'faustwasm', 'libfaust-wasm', 'libfaust-wasm.js');
if (!existsSync(wasmJs)) {
  console.error(`[FAIL] 找不到 faustwasm 运行时: ${wasmJs}`);
  console.error('       先装依赖:  cd faust && npm install');
  process.exit(1);
}
const libFaust = new LibFaust(await instantiateFaustModuleFromFile(wasmJs));
const compiler = new FaustCompiler(libFaust);

const results = [];
for (const t of targets) {
  // 每个模块一个全新 generator：gen.factory 会被下一个模块覆盖
  results.push(await buildOne(compiler, new FaustMonoDspGenerator(), t, { known, unsupported }));
}

const failed = results.filter(r => !r.ok);
console.log(`\n=== 合计 ${results.length - failed.length}/${results.length} 成功 ===`);
if (failed.length) {
  console.error(`失败: ${failed.map(r => r.name).join(', ')}`);
  process.exit(1);
}
if (!process.env.ERRA_FAUST_JOB) console.log(`产物: ${path.relative(process.cwd(), OUT_DIR)}/`);
