"""Assemble the pinned Mac inputs once, then verify offline or run the native Intel smoke."""
import argparse
import hashlib
import json
import os
import platform
import shutil
import subprocess as sp
import sys
import tarfile
import tempfile
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1]
LOCK = 'deb2b6200b0aa9c93f469334052eee0c3a222f54d585e147e0c84604341c9c69'
JUCE = '51a8a6d7aeae7326956d747737ccf1575e61e209'
VITAL = 'errasynth-vital-source-0.4.21'
WT = 'wasmtime-v49.0.1-x86_64-macos-c-api.tar.xz'


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def asset(root, cache, base, name, size, digest):
    print('Checking', name, flush=True)
    if cache:
        file = cache / name
    else:
        file = root / name
        for attempt in range(3):
            reply = sp.run(['curl', '-q', '--fail', '--silent', '--location', '--proto', '=https',
                            '--proto-redir', '=https', '--connect-timeout', '25', '--max-time', '240',
                            '--max-filesize', str(size), '-o', file, '-w', '%{http_code}', base + name],
                           capture_output=True)
            if reply.returncode == 0 and reply.stdout == b'200' and file.stat().st_size == size:
                break
            print('Incomplete transfer', attempt + 1, 'curl', reply.returncode, flush=True)
            file.unlink(missing_ok=True)
        else:
            raise SystemExit('Download failed for ' + name)
    require(file.is_file() and not file.is_symlink() and file.stat().st_size == size
            and sha(file.read_bytes()) == digest, 'Wrong length or SHA256 for ' + name)
    return file


def juce_archive(root, cache):
    repo = root / 'upstream'
    repo.mkdir()

    def git(*args):
        return sp.check_output(['git', '-c', 'core.autocrlf=false', *args], cwd=repo,
                               stderr=sp.DEVNULL, timeout=300).strip()

    git('init', '-q')
    upstream = cache / 'JUCE' if cache else 'https://github.com/juce-framework/JUCE.git'
    git('fetch', '-q', '--depth=1', '--no-tags', upstream, JUCE)
    require(git('rev-parse', 'FETCH_HEAD') == JUCE.encode(), 'Wrong JUCE commit')
    git('read-tree', JUCE)
    git('apply', '--cached', '--ignore-space-change', '--whitespace=nowarn', SOURCE / 'patches/juce-errasynth.patch')
    tree = git('write-tree').decode()
    require(tree == 'c6da38450be6dc630c7536922cfac7f8f77c41b5', 'Wrong patched JUCE tree')
    out = root / 'juce.tar'
    git('archive', '--format=tar', '-o', out, tree, 'modules', 'extras/Build', 'CMakeLists.txt', 'LICENSE.md', 'README.md')
    return out


def prepare(root, cache):
    raw = (SOURCE / 'scripts/mac_intel_manifest.json').read_bytes()
    require(sha(raw) == LOCK, 'Changed Mac input manifest')
    manifest = json.loads(raw)
    kit = root / 'kit'
    kit.mkdir()
    pending = dict(manifest['source'])

    def put(key, data):
        require(sha(data) == pending.pop(key, None), 'Unexpected or changed input ' + key)
        target = kit / key
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)

    for key in list(pending):
        if key.startswith(('JUCE/', 'vital-src/')):
            continue
        name = 'docs/MACOS_BUILD.md' if key == 'START.md' else key.removeprefix('opensynth/')
        src = SOURCE / name
        require(src.is_file() and not src.is_symlink() and src.resolve().is_relative_to(SOURCE), 'Missing ' + key)
        put(key, src.read_bytes())

    print('Checking JUCE', JUCE, flush=True)
    juce = juce_archive(root, cache)
    vital = asset(root, cache, 'https://github.com/Erraticer/errasynth/releases/download/v0.4.21/',
                  VITAL + '.tar.gz', 9752173, 'c9c2db80bbce2b96e73db0eb1c35b8c5048bb89b6a9a625854aea8d7fd661e1b')
    for archive, prefix, folder in ((juce, '', 'JUCE/'), (vital, VITAL + '/', 'vital-src/')):
        with tarfile.open(archive) as tf:
            for item in tf:
                if not item.name.startswith(prefix):
                    continue
                key = ('JUCE/' if archive == juce else '') + item.name[len(prefix):]
                if key.startswith(folder) and key in manifest['source']:
                    require(item.isfile(), 'Not a regular file ' + key)
                    put(key, tf.extractfile(item).read())
    require(not pending, 'Incomplete source selection')
    (kit / 'manifest.json').write_bytes(raw)
    dep = asset(root, cache, 'https://github.com/bytecodealliance/wasmtime/releases/download/v49.0.1/',
                WT, 15038140, '749f3137b3e07a78a9ed0d07142ddc102825ed2eb6c03c343905e98be9a2c111')
    (kit / 'deps').mkdir()
    shutil.copyfile(dep, kit / 'deps' / WT)
    print('Matched', len(manifest['source']), 'source files and Intel Wasmtime. Manifest', LOCK, flush=True)
    return kit


def native_intel():
    require(sys.platform == 'darwin' and platform.machine() == 'x86_64', 'Native Intel Mac required')

    def query(key):
        return sp.run(['/usr/sbin/sysctl', '-in', key], capture_output=True, text=True).stdout.strip()

    require(query('machdep.cpu.vendor') == 'GenuineIntel' and query('sysctl.proc_translated') != '1'
            and query('hw.optional.arm64') != '1', 'Cannot verify native Intel hardware')
    for tool in ('git', 'bash', 'curl', 'python3', 'cmake', 'ninja', 'xcrun', 'lipo'):
        require(shutil.which(tool), 'Missing ' + tool)


def check_build(work):
    report = work / 'report'
    summary = json.loads((report / 'summary.json').read_bytes())
    require(summary['result'] == 'passed' and summary['manifest_sha256'] == LOCK
            and summary['machine'] == 'x86_64' and summary['architectures'] == ['x86_64']
            and all(summary['stages'][k] == 'passed' for k in ('source', 'simd', 'dependency', 'configure', 'build', 'probes'))
            and summary['stages']['staging'] == 'not_run', 'Incomplete Intel build')
    for name, markers in [('build', ['x86_64 SSE2', 'four-lane multiply/add PASS']),
                          ('live-demo', ['PASS MPE upper master index 15 and independent member bend', 'PASS live demo'])]:
        lines = (report / (name + '.log')).read_text(encoding='utf8', errors='replace').splitlines()
        for marker in markers:
            require(lines.count(marker) == 1, 'Missing or duplicate ' + marker)
            print(marker)
    app = work / 'build/ErraSynth_artefacts/Release/Standalone/ErraSynth.app/Contents/MacOS/ErraSynth'
    require(app.is_file() and not app.is_symlink() and sp.check_output(['lipo', '-archs', app]).split() == [b'x86_64'],
            'Wrong standalone architecture')
    print('PASS Intel Standalone SHA256', sha(app.read_bytes()))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument('--build-only', action='store_true')
    mode.add_argument('--verify-cache', type=Path, help='Offline source check with JUCE Git mirror and two archives')
    args = ap.parse_args()
    cache = args.verify_cache.resolve(strict=True) if args.verify_cache else None
    os.environ.update(GIT_TERMINAL_PROMPT='0', GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM='1',
                      GIT_ALLOW_PROTOCOL='file' if cache else 'https', PYTHONDONTWRITEBYTECODE='1', PYTHONNOUSERSITE='1')
    if not cache:
        native_intel()
    with tempfile.TemporaryDirectory(prefix='erra-intel-') as tmp:
        kit = prepare(Path(tmp), cache)
        flags = ['--verify'] if cache else ['--build-only', '--jobs', '2', '--live-demo']
        print('Running', *flags, flush=True)
        proc = sp.run(['bash', 'build-macos.sh', *flags], cwd=kit, stdout=sp.DEVNULL, stderr=sp.STDOUT)
        work, = (kit / 'runs').glob('mac-*')
        summary = json.loads((work / 'report/summary.json').read_bytes())
        require(proc.returncode == 0 and summary['result'] == 'passed',
                'Mac step failed at ' + str(summary.get('failed_stage', 'bootstrap')))
        if cache:
            print('PASS offline source verification')
        else:
            check_build(work)


if __name__ == '__main__':
    try:
        main()
    except (OSError, sp.SubprocessError, ValueError, KeyError, tarfile.TarError) as exc:
        raise SystemExit('Intel preparation failed: ' + type(exc).__name__) from None
