// Build a user effect without writing to the factory source or output trees.
import { spawnSync } from 'node:child_process';
import { existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, writeFileSync, renameSync, rmSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.dirname(fileURLToPath(import.meta.url));
const work = path.join(root, 'work');
const [action, id, ...extra] = process.argv.slice(2);

function run() {
  if (!['new', 'build'].includes(action) || extra.length || !/^[A-Za-z_][A-Za-z0-9_]{0,47}$/.test(id || '')
      || /^(con|prn|aux|nul|com\d|lpt\d)$/i.test(id)) {
    throw Error('Usage: node module.mjs new my_drive | node module.mjs build my_drive');
  }
  if (readdirSync(path.join(root, 'src')).some(file => file.toLowerCase() === id.toLowerCase() + '.dsp'))
    throw Error('Choose a new name to avoid shadowing a factory effect.');
  mkdirSync(work, {recursive:true});
  const file = path.join(work, id+'.dsp');
  if (action === 'new') {
    if (existsSync(file)) throw Error('Source already exists. Edit it and use build instead.');
    const template = readFileSync(path.join(root,'starter','soft_drive.dsp'),'utf8');
    writeFileSync(file, template.replace('declare name "soft_drive"', 'declare name "' + id + '"'), {flag:'wx'});
    return {source:file, next:'node module.mjs build '+id};
  }
  if (!existsSync(file)) throw Error('Missing source: ' + file);
  if (!existsSync(path.join(root,'node_modules','@grame','faustwasm','dist','esm','index.js')))
    throw Error(existsSync(path.join(root, 'offline'))
      ? 'In faust run npm ci --offline --ignore-scripts --no-audit --no-fund, then retry build.'
      : 'In faust run npm ci --ignore-scripts --no-audit --no-fund. For a fresh offline machine use the offline ModuleKit.');
  // Both checks consume the same immutable source copy. A failed build never
  // replaces a module that a DAW project may still reference.
  const temp = mkdtempSync(path.join(work, '.checking-'));
  try {
    const input = path.join(temp, id+'.dsp');
    writeFileSync(input, readFileSync(file), {flag:'wx'});
    for (const args of [['build.mjs',input],['build.mjs','--check',input],['tools/render_check.mjs',id]]) {
      const child = spawnSync(process.execPath, args, {cwd:root, windowsHide:true,
        env:{...process.env, ERRA_FAUST_JOB:temp}, timeout:30000, killSignal:'SIGKILL',
        stdio:['ignore',2,2]});
      if (child.error) throw child.error;
      if (child.status !== 0) throw Error('Failed: '+args[0]+'. See diagnostics above.');
    }
    const product = path.join(temp, 'out', id);
    const info = JSON.parse(readFileSync(path.join(product,id+'.json'),'utf8'));
    const version = mkdtempSync(path.join(work,id+'-'));
    const folder = path.join(version,id);
    renameSync(product,folder);
    return {source:file, folder, wasm:path.join(folder,id+'.wasm'), metadata:path.join(folder,id+'.json'),
      inputs:info.inputs, outputs:info.outputs, checks:['compile','imports','offline'], installed:false};
  } finally {
    rmSync(temp,{recursive:true,force:true});
  }
}

try {
  console.log(JSON.stringify({ok:true,...run()}));
} catch (error) {
  console.log(JSON.stringify({ok:false,error:error.message}));
  process.exitCode = 1;
}
