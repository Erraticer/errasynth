"""Assemble the pinned Mac inputs once, then verify offline or run the native Mac smoke."""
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
LOCK = '2dd4f1aaef6c911d570d0e668956fe5eb49515431fa610d539c2cdb4d50a6750'
JUCE = '51a8a6d7aeae7326956d747737ccf1575e61e209'
VITAL = 'errasynth-vital-source-0.4.21'
PINS = {
    'arm64': ('aarch64', 13008128, '5dd2eb69091572ff7d6cda38810dc63abd779e7de00025978541578931056de3'),
    'x86_64': ('x86_64', 15038140, '749f3137b3e07a78a9ed0d07142ddc102825ed2eb6c03c343905e98be9a2c111'),
}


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
    require(tree == '6cfbb0e6fc79c37f1e7be0d31e62c7a810ae0737', 'Wrong patched JUCE tree')
    out = root / 'juce.tar'
    git('archive', '--format=tar', '-o', out, tree, 'modules', 'extras/Build', 'CMakeLists.txt', 'LICENSE.md', 'README.md')
    return out


def prepare(root, cache, arch):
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
    tag, size, digest = PINS[arch]
    archive = 'wasmtime-v49.0.1-' + tag + '-macos-c-api.tar.xz'
    dep = asset(root, cache, 'https://github.com/bytecodealliance/wasmtime/releases/download/v49.0.1/',
                archive, size, digest)
    (kit / 'deps').mkdir()
    shutil.copyfile(dep, kit / 'deps' / archive)
    print('Matched', len(manifest['source']), 'source files and ' + arch + ' Wasmtime. Manifest', LOCK, flush=True)
    return kit


def native(arch):
    require(sys.platform == 'darwin' and platform.machine() == arch, 'Expected native Mac ' + arch)

    def query(key):
        return sp.run(['/usr/sbin/sysctl', '-in', key], capture_output=True, text=True).stdout.strip()

    require(query('sysctl.proc_translated') != '1', 'Translated process')
    if arch == 'arm64':
        require(query('hw.optional.arm64') == '1', 'Expected Apple Silicon')
    else:
        require(query('machdep.cpu.vendor') == 'GenuineIntel' and query('hw.optional.arm64') != '1',
                'Expected Intel hardware')
    for tool in ('git', 'bash', 'curl', 'python3', 'cmake', 'ninja', 'xcrun', 'lipo', 'codesign'):
        require(shutil.which(tool), 'Missing ' + tool)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument('--native', action='store_true')
    mode.add_argument('--verify-cache', type=Path, help='Offline source check with JUCE Git mirror and two archives')
    ap.add_argument('--arch', required=True, choices=tuple(PINS))
    ap.add_argument('--output', type=Path, help='New directory for reviewed outputs of a native run')
    args = ap.parse_args()
    require(not args.output or args.native, 'Export requires native acceptance')
    cache = args.verify_cache.resolve(strict=True) if args.verify_cache else None
    os.environ.update(GIT_TERMINAL_PROMPT='0', GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM='1',
                      GIT_ALLOW_PROTOCOL='file' if cache else 'https', PYTHONDONTWRITEBYTECODE='1', PYTHONNOUSERSITE='1')
    if not cache:
        native(args.arch)
        os.environ.pop('ERRA_VERIFIED_MAC_COMMIT', None)
        if os.environ.get('GITHUB_ACTIONS') == 'true':
            rev = sp.check_output(['git', 'rev-parse', 'HEAD'], cwd=SOURCE, text=True).strip()
            require(rev == os.environ.get('GITHUB_SHA'), 'Wrong workflow revision')
            os.environ['ERRA_VERIFIED_MAC_COMMIT'] = rev
    with tempfile.TemporaryDirectory(prefix='erra-mac-') as tmp:
        home = Path(tmp) / 'home'
        home.mkdir()
        os.environ.update(HOME=str(home), CFFIXED_USER_HOME=str(home), XDG_CACHE_HOME=str(home / 'cache'),
                          XDG_CONFIG_HOME=str(home / 'config'), TMPDIR=tmp, TMP=tmp, TEMP=tmp)
        kit = prepare(Path(tmp), cache, args.arch)
        if cache:
            proc = sp.run(['bash', 'build-macos.sh', '--verify'], cwd=kit, stdout=sp.DEVNULL, stderr=sp.STDOUT)
            reports = list((kit / 'runs').glob('mac-*/report/summary.json'))
            require(proc.returncode == 0 and len(reports) == 1
                    and json.loads(reports[0].read_bytes())['result'] == 'passed', 'Offline source check failed')
            print('PASS offline source verification')
            return

        sys.path.insert(0, str(SOURCE / 'scripts/mac_intel_host'))
        import acceptance
        work, mac, tested = acceptance.run(kit, LOCK, args.arch)
        if args.output:
            import delivery
            delivery.collect(kit, work, args.output.resolve(), args.arch, LOCK, mac, tested)


if __name__ == '__main__':
    try:
        main()
    except Exception as exc:
        # Never echo commands, tool output, credentials or paths in a traceback.
        raise SystemExit('Mac check failed: ' + type(exc).__name__) from None
