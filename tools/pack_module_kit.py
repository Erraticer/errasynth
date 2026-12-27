"""Export the Faust developer kit from a checkout without npm or a native build."""
import argparse
import base64
import hashlib
import json
import os
import shutil
import tempfile
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]
# Exact example names and extra assets. Never walk a user's src/ or out/.
FACTORY = {
    'color_machine': ('color_machine.png',),
    'glitch_crush': ('glitch_crush.png',),
    'lofi_tape': (),
    'duck_shape': (),
    'Tidefold': ('wet.png',),  # referenced by the backwards-compatible canvas
    'tide_teeth': (),
}


def files():
    yield 'faust/starter/START_HERE.html', 'START_HERE.html'
    for path in ('LICENSE', 'LICENSE-AGPL-3.0.txt', 'NOTICE.md',
                 'Source/usermod/libm_shim.h',
                 'faust/AUTHORING.md', 'faust/UI_GUIDE.md', 'faust/README.md',
                 'faust/starter/soft_drive.dsp', 'faust/AGENT.md',
                 'faust/module.mjs', 'faust/build.mjs', 'faust/tools/render_check.mjs',
                 'faust/package.json', 'faust/package-lock.json'):
        yield path, path
    for name, artwork in FACTORY.items():
        source = 'faust/src/' + name + '.dsp'
        yield source, source
        for filename in (name + '.json', name + '.wasm', name + '.ui.json', *artwork):
            path = f'faust/out/{name}/{filename}'
            yield path, path


def bundle_dependencies(faust, cache):
    """Copy only lockfile-pinned tarballs. Never ship the npm cache or credentials."""
    lock_path = faust / 'package-lock.json'
    lock = json.loads(lock_path.read_text(encoding='utf-8'))
    offline = faust / 'offline'
    offline.mkdir()
    sources = ['Unmodified npm archives for offline installation.',
               'Each archive contains its upstream license and package metadata.', '']
    for name, entry in lock['packages'].items():
        if not name:
            continue
        algorithm, _, digest = entry['integrity'].partition('-')
        if algorithm != 'sha512':
            raise ValueError(f'Expected sha512 integrity for {name}')
        key = base64.b64decode(digest, validate=True).hex()
        if len(key) != 128:
            raise ValueError(f'Invalid sha512 integrity for {name}')
        source = Path(cache) / '_cacache/content-v2/sha512' / key[:2] / key[2:4] / key[4:]
        if not source.is_file():
            raise FileNotFoundError(f'Missing {name} in npm cache. Run npm ci --ignore-scripts in faust first.')
        data = source.read_bytes()
        if hashlib.sha512(data).hexdigest() != key:
            raise ValueError(f'Corrupt npm cache for {name}')
        filename = key[:32] + '.tgz'
        (offline / filename).write_bytes(data)
        sources.extend([f"{name.rsplit('node_modules/', 1)[-1]} {entry['version']} ({entry.get('license', 'see package')})",
                        filename, entry['resolved'], ''])
        entry['resolved'] = 'file:offline/' + filename
    (offline / 'SOURCES.txt').write_text('\n'.join(sources), encoding='utf-8')
    lock_path.write_text(json.dumps(lock, indent=2) + '\n', encoding='utf-8')


def pack(dest, archive=False, offline_cache=None, kit_dir=None):
    dest = Path(dest).resolve()
    if dest.exists():
        raise FileExistsError(f'Choose a new output path: {dest}')
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as stage:
        folder = Path(stage) / 'ModuleKit'
        if kit_dir:
            from windows_delivery import kit_files
            if offline_cache:
                raise ValueError('Choose offline kit OR npm cache')
            inputs = kit_files(Path(kit_dir), source_input=True)
            for source, name in files():
                if name != 'faust/package-lock.json' and inputs[name] != (ROOT / source).read_bytes():
                    raise ValueError(f'Offline kit differs from checkout: {name}')
            for name, data in inputs.items():
                out = folder / name
                out.parent.mkdir(parents=True, exist_ok=True)
                out.write_bytes(data)
        else:
            export_checkout(folder, offline_cache)
        if archive:
            with ZipFile(dest, 'x', compression=ZIP_DEFLATED) as bundle:
                for item in sorted(folder.rglob('*')):
                    if item.is_file():
                        bundle.write(item, item.relative_to(stage).as_posix())
        else:
            folder.rename(dest)


def export_checkout(folder, offline_cache):
    for source, name in files():
        out = folder / name
        out.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / source, out)
    if offline_cache:
        bundle_dependencies(folder / 'faust', offline_cache)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path, help='New kit directory, or ZIP path with --zip')
    parser.add_argument('--zip', action='store_true')
    parser.add_argument('--offline-cache', type=Path, default=os.environ.get('ERRA_MODULE_KIT_NPM_CACHE'),
                        help='Bundle verified compiler archives from the directory printed by npm config get cache')
    parser.add_argument('--kit-dir', type=Path, default=os.environ.get('ERRA_MODULE_KIT_DIR'),
                        help='Use the complete reviewed offline kit instead of npm cache')
    args = parser.parse_args()
    pack(args.output, args.zip, args.offline_cache, args.kit_dir)
