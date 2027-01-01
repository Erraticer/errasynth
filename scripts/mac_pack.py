"""Create a private worktree kit; no index writes, no network and no binary runtime."""
import argparse
import hashlib
import gzip
import sys
import io
import json
import os
import re
import subprocess
import shutil
import tarfile
import tempfile
from pathlib import Path
from mac_build import SRC, ROOT, require, run, sha


def inventory(path):
    return sorted(p.relative_to(path).as_posix() for p in path.rglob('*') if p.is_file())


def git(path, *args):
    return subprocess.check_output(['git', '--no-optional-locks', '-C', path, *args]).decode().rstrip('\n')


def candidates(path, frozen):
    if frozen:
        return inventory(path)
    names = git(path, 'ls-files', '-z', '--cached', '--others', '--exclude-standard')
    return sorted(set(p for p in names.split('\0') if p and (path / p).is_file()))


FACTORY_SKINS = ('resources/skins/NeuLight.erratheme', 'installer/Skins/Graphite.erratheme',
                 'installer/Skins/Mist.erratheme', 'installer/Skins/Porcelain.erratheme')


sys.path.insert(0, str(SRC / 'tools'))
from pack_module_kit import files as module_files
MODULE_INPUTS = {p for p, _ in module_files()}


def include(path):
    if path.startswith('resources/fonts/MiSans'):
        return False
    if path in FACTORY_SKINS or path in MODULE_INPUTS:
        return True
    if path in ['LICENSE', 'LICENSE-AGPL-3.0.txt', 'NOTICE.md', 'CMakeLists.txt', 'build-macos.sh',
                'pack-macos-source.sh', 'scripts/setup-vital.sh', 'docs/MACOS_BUILD.md',
                'docs/LINUX.md', 'docs/product_facts.json', 'docs/AGENT_QUICKSTART_ZH.md', 'docs/PRODUCT_BRIEF.md']:
        return True
    if path.startswith(('docs/mac-licences/', 'Source/', 'cmake/', 'patches/', 'faust/out/', 'resources/',
                        'third_party/wasmtime/include/', 'third_party/onnxruntime/include/')):
        return not path.endswith(('.onnx', '.orig', '.rej', '.log')) and '.bak-' not in path
    if path.startswith(('third_party/wasmtime/', 'third_party/onnxruntime/')):
        return path.split('/')[-1] in ('LICENSE', 'README.md')
    if path in ('tools/vst3_cc_probe/CMakeLists.txt', 'tools/vst3_cc_probe/main.cpp'):
        return True
    if path.startswith('tools/'):
        return (path.count('/') == 1 and path.endswith(('.cpp', '.py', '.h'))) or path == 'tools/skills/errasynth/SKILL.md'
    return path in ('scripts/mac_pack.py', 'scripts/mac_build.py', 'scripts/mac_simd.cpp')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('output', type=Path, help='New path ending in .tar.gz')
    ap.add_argument('--frozen', type=Path, help='Private frozen baseline with origin.json, JUCE/ and vital-src/')
    args = ap.parse_args()
    out = args.output.resolve()
    require(not out.exists() and out.name.endswith('.tar.gz'), 'Choose a new .tar.gz output file')
    base = args.frozen.resolve() if args.frozen else ROOT
    juce = base / 'JUCE'
    vital = base / 'vital-src'
    if args.frozen:
        origin = json.loads((base / 'origin.json').read_text(encoding='utf8'))
        commit, fork = (origin[k]['head'] for k in ('opensynth', 'JUCE'))
    else:
        commit, fork = (git(p, 'rev-parse', 'HEAD') for p in (SRC, juce))
    require(re.fullmatch('[0-9a-f]{40}', commit) and re.fullmatch('[0-9a-f]{40}', fork), 'Unknown revision')
    inputs = {'opensynth/' + n: SRC / n for n in candidates(SRC, args.frozen) if include(n)}
    for n in candidates(juce, args.frozen):
        if n.startswith(('extras/Build/', 'modules/')) or n in ('CMakeLists.txt', 'LICENSE.md', 'README.md'):
            inputs['JUCE/' + n] = juce / n
    for n in inventory(vital):
        if n.startswith(('src/', 'third_party/json/', 'third_party/concurrentqueue/', 'third_party/kissfft/')) or n in ('LICENSE', 'README.md'):
            inputs['vital-src/' + n] = vital / n
    inputs.update({'build-macos.sh': SRC / 'build-macos.sh', 'START.md': SRC / 'docs/MACOS_BUILD.md'})
    for key, path in inputs.items():
        require(not path.is_symlink() and path.resolve().is_relative_to({'opensynth': SRC, 'JUCE': juce,
                'vital-src': vital}.get(key.split('/')[0], SRC)), 'Unsafe input ' + key)
        require(not set(path.parts).intersection(('.git', '__pycache__', 'node_modules', '.wrangler', '_notes')),
                'Unexpected input ' + key)
        require(not re.search(r'(?i)\.(exe|lib|dll|dylib|a|obj|pdb|zip|onnx|key|p12|pfx|pem|env|pyc)$', key),
                'Unexpected payload ' + key)
    require(len(set(k.casefold() for k in inputs)) == len(inputs), 'Case collision in archive')
    cmake = (SRC / 'CMakeLists.txt').read_text(encoding='utf8')
    version = re.search(r'project\(ErraSynth VERSION ([0-9.]+)\)', cmake)[1]
    for f in re.findall(r'\b(?:tools|Source)/[\w/]+\.(?:h|cpp|py)\b', cmake):
        require('opensynth/' + f in inputs, f)
    for f in sorted(MODULE_INPUTS):
        require('opensynth/' + f in inputs, 'Missing ModuleKit input ' + f)
    for f in FACTORY_SKINS:
        require('opensynth/' + f in inputs, 'Missing factory skin: ' + f)
    for f in ('tools/pack_agent_bridge.py', 'tools/errasynth_mcp.py', 'tools/errasynth_client.py',
              'tools/agent_draft.py', 'tools/agent_feedback.py', 'docs/AGENT_QUICKSTART_ZH.md',
              'Source/DemoPlayback.h', 'Source/LiveDemo.h', 'Source/ui/DemoTransport.h',
              'Source/ui/PosixAgentPanel.h', 'tools/agent_probe.cpp', 'tools/live_demo_test.cpp', 'Source/PresetAssetWriter.h', 'Source/Audio/ControlSnapshot.h', 'Source/VoiceCounts.h', 'tools/frame_probe.cpp',
              'tools/frame_reuse_test.py', 'resources/presets/Default.errasynth', 'resources/branding/ErraSynth.png'):
        require('opensynth/' + f in inputs, f)
    for name in ('color_machine', 'duck_shape', 'glitch_crush', 'lofi_tape', 'Tidefold', 'tide_teeth'):
        stem = 'opensynth/faust/out/' + name + '/' + name
        require(inputs[stem + '.wasm'].read_bytes()[:8] == b'\0asm\x01\0\0\0', stem)
        for ext in ('.json', '.ui.json'):
            json.loads(inputs[stem + ext].read_text(encoding='utf-8-sig'))
    for mascot in ('Pip', 'Bobo'):
        stem = 'opensynth/resources/mascots/' + mascot + '/'
        json.loads(inputs[stem + 'mascot.json'].read_text(encoding='utf8'))
        for pose, count in [('active', 8), ('idle', 4)]:
            for i in range(count):
                require(inputs[stem + f'{pose}/{i:02}.png'].read_bytes().startswith(b'\x89PNG'), stem)
    run('git', '-C', juce, 'apply', '--reverse', '--check', '--ignore-space-change',
        SRC / 'patches/juce-errasynth.patch')
    hashes = {k: sha(p) for k, p in sorted(inputs.items())}
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        work = Path(tmp)
        # Fingerprint exactly the data being shipped, even if the original
        # Vital checkout also contains another JUCE or a Firebase SDK.
        staged = work / 'vital-src'
        for key, path in inputs.items():
            if key.startswith('vital-src/'):
                dst = work / key
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(path, dst)
                require(sha(dst) == hashes[key], 'Changed during staging: ' + key)
        env = dict(os.environ, VITAL_SRC=str(staged), VITAL_DST=str(work / 'engine'),
                   ERRA_MAC_KIT='1')
        run('bash', SRC / 'scripts/setup-vital.sh', '--verify-snapshot', env=env)
        run('bash', SRC / 'scripts/setup-vital.sh', env=env)
        engine = {k: sha(work / 'engine' / k) for k in inventory(work / 'engine')}
        require(not any(k.endswith(('.orig', '.rej')) for k in engine), 'Patch left backups')
        meta = dict(version=version, base=commit, juce=fork, tree='worktree with Mac changes',
                    source=hashes, engine=engine)
        content = json.dumps(meta, ensure_ascii=False, indent=2).encode('utf8')
        prefix = 'ErraSynth-Mac/'
        archive = work / 'kit.tar.gz'
        with gzip.GzipFile(archive, 'wb', compresslevel=5, mtime=0) as compressed, tarfile.open(fileobj=compressed, mode='w') as tf:
            for k in sorted([*hashes, 'manifest.json']):
                b = content if k == 'manifest.json' else inputs[k].read_bytes()
                if k != 'manifest.json':
                    require(hashlib.sha256(b).hexdigest() == hashes[k], 'Input changed: ' + k)
                info = tarfile.TarInfo(prefix + k)
                info.mode = 0o755 if k.endswith('.sh') else 0o644
                info.size = len(b)
                tf.addfile(info, io.BytesIO(b))
        with tarfile.open(archive) as tf:
            expected = {**hashes, 'manifest.json': hashlib.sha256(content).hexdigest()}
            for item in tf:
                require(item.isfile() and item.name.startswith(prefix), item.name)
                require(hashlib.sha256(tf.extractfile(item).read()).hexdigest()
                        == expected.pop(item.name[len(prefix):]), item.name)
            require(not expected, 'Incomplete archive')
        if not args.frozen:
            require(commit == git(SRC, 'rev-parse', 'HEAD') and fork == git(juce, 'rev-parse', 'HEAD'),
                    'Revision changed during packing')
            require(set(k for k in candidates(SRC, False) if include(k)) ==
                    {k.split('/', 1)[1] for k in hashes if k.startswith('opensynth/')},
                    'Worktree inventory changed during packing')
        require(all(sha(path) == hashes[key] for key, path in inputs.items()), 'Source changed during packing')
        archive.rename(out)
    print('Verified', len(hashes) + 1, 'archive files;', len(engine), 'patched engine files')
    print('SHA256', sha(out), out.name)


if __name__ == '__main__':
    main()
