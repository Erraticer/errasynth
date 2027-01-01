"""Offline Windows inputs. Local builds warn, ERRA_PUBLIC_WINDOWS=1 fails closed."""
import argparse
import hashlib
import io
import os
from pathlib import Path
import re
import subprocess
import sys
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
ORIGINAL = '19d6b4baf85a3b0284cf462ed62f56bf33be23077461bafa93abc39c1ec1f181'
KIT = 'be4ddbfc22d30cbb44526a4bced490a0bf32ddceb8274466da9cf36b4d1129f5'
BASE = 'e33455c5d3e805b61998f3de1c36962e7c12c8c31117795f47513506ad2c2798'
ZIP = '61800e5560fa74e4a0ccde3917208d37d73110fd8c64778fa219311bf348dbb0'
REPO = 'https://github.com/Erraticer/errasynth'
COMPILER = 'ErraSynth-ModuleKit-Windows-source-0.4.24.zip'
PORTABLE = '7b8848438a5836131ce6715a4a91077a0fbba171d219e969c3fb9fda9c29c2f5'
SDK = ('compiler-rt-LICENSE.txt', 'Emscripten-AUTHORS.txt', 'Emscripten-LICENSE.txt', 'libcxx-LICENSE.txt', 'libcxxabi-LICENSE.txt', 'libunwind-LICENSE.txt', 'llvm-libc-LICENSE.txt', 'musl-COPYRIGHT.txt')


def require(ok, message):
    if not ok:
        raise ValueError(message)


def fingerprint(files):
    rows = ''.join(hashlib.sha256(files[n]).hexdigest() + '  ' + n + '\n'
                   for n in sorted(files))
    return hashlib.sha256(rows.encode()).hexdigest()


def regular(path):
    require(not path.is_symlink() and not (getattr(path.stat(), 'st_file_attributes', 0) & 1024),
            f'Linked input: {path}')


def read_tree(root):
    regular(root)
    files = {}
    for p in root.iterdir():
        regular(p)
        if p.is_dir():
            files.update({p.name + '/' + k: v for k, v in read_tree(p).items()})
        else:
            require(p.is_file(), f'Unexpected input: {p}')
            files[p.name] = p.read_bytes()
    return files


def kit_files(root, *, source_input=False):
    files = read_tree(root)
    # Only these documentation files differ from the reviewed compiler input.
    # Never allow the earlier versions through the final staging check.
    if source_input and fingerprint(files) == ORIGINAL:
        for name in ('NOTICE.md', 'faust/README.md', 'faust/UI_GUIDE.md'):
            files[name] = (ROOT / name).read_bytes()
    require(len(files) == 45 and fingerprint(files) == KIT,
            'Expected exactly the reviewed 45-file offline ModuleKit, including lock and two TGZs')
    return files


def supplement(path):
    data = Path(path).read_bytes()
    require(hashlib.sha256(data).hexdigest() == ZIP, 'Unexpected Windows licence ZIP')
    with ZipFile(io.BytesIO(data)) as z:
        names = z.namelist()
        require(len(names) == len(set(n.casefold() for n in names)) == 47 and
                all(re.fullmatch(r'licences/[a-zA-Z0-9_.+ -]+', n) and
                    n.split('/')[1] not in ('.', '..') for n in names), 'Invalid licence paths')
        return {n.split('/')[1]: z.read(n) for n in names}


def distribution_supplement(path):
    """Verify the original archive first. Only our packaging note differs on disk."""
    files = supplement(path)
    name = 'Windows-BRIDGE.md'
    old = ('# Windows x64 · optional ErraSynth Agent Bridge\n\n'
           'The instrument can include the Bridge. FX does not need the Bridge.').encode()
    new = ('# Windows x64 · ErraSynth Agent Bridge\n\n'
           'The Windows instrument installer installs or updates the Bridge even for '
           'VST3-only installations. Registering the personal Skill is optional. '
           'The instrument ZIP includes the Bridge under Standalone/AgentBridge/. '
           'The FX installer and FX ZIP do not include the Bridge.').encode()
    require(files.get(name, b'').startswith(old), 'Unexpected Windows Bridge notice')
    files[name] = new + files[name][len(old):]
    return files


def check_inputs(env):
    mode = env.get('ERRA_PUBLIC_WINDOWS', '0')
    require(mode in ('0', '1'), 'Set ERRA_PUBLIC_WINDOWS to 0 or 1')
    kit = env.get('ERRA_MODULE_KIT_DIR')
    archive = env.get('ERRA_WINDOWS_LICENCES')
    if kit:
        require(not env.get('ERRA_MODULE_KIT_NPM_CACHE'), 'Choose offline kit OR npm cache')
        kit_files(Path(kit), source_input=True)
    extra = distribution_supplement(archive) if archive else {}
    portable = env.get('ERRA_PORTABLE_SOURCE')
    if portable:
        require(extra, 'SDK notices require the Windows supplement')
        raw = Path(portable).read_bytes()
        require(hashlib.sha256(raw).hexdigest() == PORTABLE, 'Unexpected PortableSource ZIP')
        with ZipFile(io.BytesIO(raw)) as z:
            for name in SDK:
                require(name not in extra, 'Duplicate SDK notice')
                extra[name] = z.read('licences/' + name)
            for name in ('NOTICE.md', 'faust/README.md', 'faust/UI_GUIDE.md'):
                require(z.read('kit-source/' + name) == (ROOT / name).read_bytes(),
                        'PortableSource document mismatch: ' + name)
    repo = env.get('ERRA_SOURCE_URL', '')
    link = env.get('ERRA_COMPILER_SOURCE_URL', '')
    if link:
        require(re.fullmatch(re.escape(REPO) + r'/releases/download/[\w.-]+/' +
                             re.escape(COMPILER), link), 'Expected the GitHub compiler source asset URL')
    missing = [n for n, ok in [('ERRA_MODULE_KIT_DIR', kit), ('ERRA_WINDOWS_LICENCES', extra),
                               ('ERRA_PORTABLE_SOURCE', portable),
                               ('ERRA_SOURCE_URL', repo in (REPO, REPO + '.git')),
                               ('ERRA_COMPILER_SOURCE_URL', link)] if not ok]
    if missing:
        reason = 'Incomplete Windows distribution inputs: ' + ', '.join(missing)
        require(mode == '0', reason)
        print('WARNING: ' + reason, file=sys.stderr)
    if mode == '0':
        print('LOCAL ONLY. Recheck with ERRA_PUBLIC_WINDOWS=1 before distribution.', file=sys.stderr)
    else:
        require(not subprocess.check_output(['git', 'status', '--porcelain'], cwd=ROOT),
                'Public input requires a clean source tree')
        print('Offline checks only. Verify anonymous access and matching source separately.')
    return extra


def stage_check(stage, extra, env, assemble=False):
    if env.get('ERRA_MODULE_KIT_DIR'):
        kits = [stage / 'Standalone/ModuleKit']
        for name in ('ErraSynth', 'ErraSynth FX'):
            bundle = stage / 'VST3' / (name + '.vst3')
            if bundle.exists():
                kits.append(bundle / 'Contents/x86_64-win/ModuleKit')
        if 'synth + fx' in (stage / 'VERSION.txt').read_text(encoding='utf8'):
            require(len(kits) == 3, 'Expected three offline kits for both products')
        require(len(kits) > 1 and set(stage.rglob('ModuleKit')) == set(kits), 'Missing or extra kit')
        for kit in kits:
            kit_files(kit)
    if extra:
        folder = stage / 'licences'
        if assemble:
            require(fingerprint(read_tree(folder)) == BASE, 'Expected the original ten licences')
            for name, data in extra.items():
                with (folder / name).open('xb') as f:
                    f.write(data)
        files = read_tree(folder)
        require(all(files.pop(k, None) == v for k, v in extra.items()) and
                fingerprint(files) == BASE, 'Changed Windows licences')
    source = stage / 'SOURCE.md'
    link = env.get('ERRA_COMPILER_SOURCE_URL', '')
    if assemble and env.get('ERRA_MODULE_KIT_DIR'):
        with source.open('a', encoding='utf8') as f:
            f.write('\n## Offline ModuleKit\n\nThis build uses the modified ESM package '
                    '0.18.5+errasynth.1 with a rebuilt Faust 2.89.2 compiler. References to '
                    'the original upstream compiler in Windows-NATIVE.md describe its history. '
                    'See faust/offline/SOURCES.txt inside ModuleKit.\n\nCompiler source: ' +
                    (link or 'unrecorded (local build only)') + '\n')
    if env.get('ERRA_PUBLIC_WINDOWS') == '1':
        text = source.read_text(encoding='utf8').splitlines()
        commit = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
        require('    git clone ' + env['ERRA_SOURCE_URL'] in text and
                '    git checkout ' + commit in text and 'Compiler source: ' + link in text,
                'SOURCE.md must identify this revision and the compiler source')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('operation', choices=('inputs', 'assemble', 'verify'))
    parser.add_argument('stage', nargs='?', type=Path)
    args = parser.parse_args()
    extra = check_inputs(os.environ)
    if args.operation != 'inputs':
        require(args.stage, 'Missing staging directory')
        stage_check(args.stage, extra, os.environ, args.operation == 'assemble')
