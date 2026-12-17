// Compare two compiled Color Machine modules with identical mono input and
// automation. Usage: node faust/tools/compare_color.mjs <reference.wasm>
import fs from 'node:fs';
import assert from 'node:assert/strict';

const current = new URL('../out/color_machine/color_machine.wasm', import.meta.url);
const meta = JSON.parse(fs.readFileSync(new URL('color_machine.json', current)));
const params = Object.fromEntries(meta.ui[0].items.map(p => [p.label, p.index]));
const N = 128;

function load(path) {
  const counts = {};
  const env = {};
  for (const f of ['sin', 'pow', 'exp', 'tan']) {
    env['_' + f + 'f'] = (...args) => {
      counts[f] = (counts[f] || 0) + 1;
      return Math[f](...args);
    };
  }
  const dsp = new WebAssembly.Instance(new WebAssembly.Module(fs.readFileSync(path)), {env}).exports;
  assert(meta.size < 8192 && dsp.memory.buffer.byteLength >= 24576 + 4*N);
  const ptr = new Uint32Array(dsp.memory.buffer);
  ptr[2048] = 16384;
  ptr[2049] = 24576;
  const input = new Float32Array(dsp.memory.buffer, 16384, N);
  const output = new Float32Array(dsp.memory.buffer, 24576, N);
  return {dsp, input, output, counts};
}

const old = load(process.argv[2]);
const next = load(current);
for (const rate of [44100, 48000, 96000]) {
  let seed = 42, error = 0, energy = 0, peak = 0;
  const blocks = Math.ceil(3 * rate / N);
  for (const m of [old, next]) {
    m.dsp.init(0, rate);
    for (const k in m.counts) m.counts[k] = 0;
  }
  for (let block = 0; block < blocks; ++block) {
    const bypass = block >= blocks - 10;
    for (let i = 0; i < N; ++i) {
      seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0;
      const t = (block*N+i)/rate;
      old.input[i] = next.input[i] = 0.22*Math.sin(2*Math.PI*(120*t+800*t*t))
                                       + 0.18*(seed/4294967296-0.5);
    }
    for (const m of [old, next]) {
      if (block % 100 === 0 && block > 0) {
        for (let k = 1; k <= 12; ++k)
          m.dsp.setParamValue(0, params['pc'+String(k).padStart(2, '0')], (k+block/100)%3 === 0 ? 1 : 0);
        m.dsp.setParamValue(0, params.depth, (block%500)/400);
        m.dsp.setParamValue(0, params.hi, 5100);
      }
      m.dsp.setParamValue(0, params.bypass, bypass ? 1 : 0);
      m.dsp.compute(0, N, 8192, 8196);
    }
    for (let i = 0; i < N; ++i) {
      const diff = next.output[i] - old.output[i];
      if (bypass) assert.equal(next.output[i], next.input[i]);
      error += diff*diff;
      energy += old.output[i]**2;
      peak = Math.max(peak, Math.abs(diff));
    }
  }
  const relativeDb = 10*Math.log10(error/energy);
  console.log({rate, relativeDb, peak, sinCallsBefore:old.counts.sin, sinCallsAfter:next.counts.sin});
  assert(energy > 0 && relativeDb < -95 && peak < 1e-4);
  assert(next.counts.sin < old.counts.sin / 100 && next.counts.pow <= old.counts.pow);
}
