"""Offline-first validation and isolated macOS builds of the ErraSynth kit."""
import argparse
import hashlib
import json
import os
import platform
import plistlib
import re
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = Path(__file__).resolve().parents[1]
WT = '49.0.1'
# https://github.com/bytecodealliance/wasmtime/releases/expanded_assets/v49.0.1
WT_PINS = {
    'arm64': (13008128, '5dd2eb69091572ff7d6cda38810dc63abd779e7de00025978541578931056de3'),
    'x86_64': (15038140, '749f3137b3e07a78a9ed0d07142ddc102825ed2eb6c03c343905e98be9a2c111'),
}
PRODUCTS = {
    'ErraSynth': ('ErraSynth', 'com.erraticer.errasynth', 'aumu', 'Opsn', 'Instrument'),
    'ErraSynthFX': ('ErraSynth FX', 'com.erraticer.errasynthfx', 'aufx', 'Opfx', 'Fx'),
}
FORMATS = {'Standalone': 'app', 'VST3': 'vst3', 'AU': 'component'}


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def sha(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        for block in iter(lambda: f.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def run(*args, capture=False, **kwargs):
    print('+', *args, flush=True)
    p = subprocess.run(args, check=True, text=True, stdout=subprocess.PIPE if capture else None, **kwargs)
    if capture:
        print(p.stdout.strip())
        return p.stdout.strip()


def check_tree(base, hashes, exact=False):
    for key, expected in hashes.items():
        p = base / key
        require(p.is_file() and not p.is_symlink() and sha(p) == expected, 'Changed or absent: ' + key)
    if exact:
        actual = {p.relative_to(base).as_posix() for p in base.rglob('*') if p.is_file()}
        require(actual == set(hashes), 'Extra input files: ' + str(sorted(actual - set(hashes))[:5]))
    print('Matched', len(hashes), 'files at', base)


def prepare(work):
    print('--- Snapshot validation ---')
    manifest = ROOT / 'manifest.json'
    m = json.loads(manifest.read_text(encoding='utf8'))
    revision = m['base'][:10] + '-mac' + sha(manifest)[:12]
    print('revision', revision, 'version', m['version'], 'JUCE', m['juce'])
    check_tree(ROOT, m['source'])
    for folder in ('opensynth', 'JUCE', 'vital-src'):
        wanted = {k for k in m['source'] if k.startswith(folder + '/')}
        extra = {p.relative_to(ROOT).as_posix() for p in (ROOT / folder).rglob('*')
                 if p.is_file() and p.name != '.DS_Store' and '__pycache__' not in p.parts} - wanted
        require(not extra, 'Unexpected source files: ' + str(sorted(extra)[:5]))
    for tool in ('bash', 'git'):
        require(shutil.which(tool), 'Missing tool: ' + tool)
    env = dict(os.environ, ERRA_MAC_KIT='1', VITAL_SRC=str(ROOT / 'vital-src'), VITAL_DST=str(work / 'vital'),
               PYTHONDONTWRITEBYTECODE='1', PYTHONUTF8='1')
    setup = SRC / 'scripts/setup-vital.sh'
    run('bash', setup, '--verify-snapshot', env=env)
    run('bash', setup, env=env)
    check_tree(work / 'vital', m['engine'], exact=True)
    for script, args in [('validate_agent_docs.py', []),
                         ('gen_agent_embedded.py', ['--out', work / 'AgentKnowledge_embedded.h'])]:
        run(sys.executable, '-B', SRC / 'tools' / script, *args, env=env)
    run(sys.executable, '-B', SRC / 'tools/errasynth_mcp.py', '--version', env=env)
    return m, revision


def wasmtime(work, archs, fetch):
    cache = ROOT / 'deps'
    cache.mkdir(exist_ok=True)
    libs = []
    for arch in archs:
        tag = {'arm64': 'aarch64', 'x86_64': 'x86_64'}[arch]
        name = f'wasmtime-v{WT}-{tag}-macos-c-api'
        file = cache / (name + '.tar.xz')
        url = f'https://github.com/bytecodealliance/wasmtime/releases/download/v{WT}/{file.name}'
        size, expected = WT_PINS[arch]
        require(not file.is_symlink(), 'Unexpected cache symlink: ' + file.name)
        missing = not file.exists()
        candidate = work / (file.name + '.part') if missing else file
        if missing:
            require(fetch, f'Missing {arch} dependency. Put {file.name} in deps/ or authorize --fetch. {url}')
            run('curl', '-q', '--fail', '--location', '--proto', '=https', '--proto-redir',
                '=https', '--retry', '2', '--connect-timeout', '30', '--max-time', '600', '-o', candidate, url)
        print('Wasmtime', arch, 'download' if missing else 'cache hit', file.name)
        require(candidate.is_file(), 'Not a file: ' + file.name)
        digest = sha(candidate)
        print('SHA256', digest, 'bytes', candidate.stat().st_size)
        for other, (_, value) in WT_PINS.items():
            if other != arch and digest == value:
                raise RuntimeError(f'Wrong Wasmtime architecture: expected {arch}, found {other}')
        require(candidate.stat().st_size == size and digest == expected,
                f'Wasmtime SHA256 mismatch for {arch}. Expected {expected} ({size} bytes)')
        pin = file.with_name(file.name + '.sha256')
        if pin.exists():
            words = pin.read_text(encoding='utf-8-sig').split()
            require(words and words[0].lower() == expected, 'Additional Wasmtime SHA256 mismatch: ' + pin.name)
        lib = work / (arch + '.a')
        with tarfile.open(candidate, 'r:xz') as tf:
            item = tf.getmember(name + '/lib/libwasmtime.a')
            require(item.isfile(), 'Not a regular static archive')
            with tf.extractfile(item) as inp, lib.open('wb') as out:
                shutil.copyfileobj(inp, out)
            header = tf.getmember(name + '/include/wasmtime.h')
            require(header.isfile() and ('#define WASMTIME_VERSION "' + WT + '"').encode()
                    in tf.extractfile(header).read(), 'Wrong Wasmtime header version')
        require(run('lipo', '-archs', lib, capture=True).split() == [arch], 'Unexpected static library slice')
        if missing:
            require(not file.exists(), 'Cache changed during fetch, retry offline')
            candidate.replace(file)
        libs.append(lib)
    result = work / 'libwasmtime.a'
    if len(libs) == 1:
        libs[0].rename(result)
    else:
        run('lipo', '-create', *libs, '-output', result)
    require(set(run('lipo', '-archs', result, capture=True).split()) == set(archs), 'Wrong library slices')
    return result


def vst3_audio_class(bundle):
    data = (bundle / 'Contents/Resources/moduleinfo.json').read_text(encoding='utf-8-sig')
    # Steinberg's moduleinfo writer may include trailing commas.
    classes = json.loads(re.sub(r',\s*([}\]])', r'\1', data))['Classes']
    audio = [c for c in classes if c['Category'] == 'Audio Module Class']
    require(len(audio) == 1, 'Wrong VST3 audio class count')
    require(re.fullmatch('[0-9A-Fa-f]{32}', audio[0]['CID']), 'Invalid VST3 CID')
    require(int(audio[0]['CID'], 16) != 0, 'Null VST3 CID')
    return audio[0]


def check_info(bundle, product, fmt, version):
    name, identifier, kind, code, category = PRODUCTS[product]
    info = plistlib.loads((bundle / 'Contents/Info.plist').read_bytes())
    require(info['CFBundleIdentifier'] == identifier and info['CFBundleShortVersionString'] == version,
            'Wrong bundle ID or version: ' + str(bundle))
    require(info['CFBundleVersion'] == version, 'Unexpected build version')
    require(info['CFBundleExecutable'] == name, 'Unexpected executable name')
    if fmt == 'AU':
        entries = info['AudioComponents']
        require(len(entries) == 1 and all(entries[0][k] == v for k, v in
            [('type', kind), ('subtype', code), ('manufacturer', 'Erra')]), 'Wrong AU tuple')
        major, minor, patch = map(int, version.split('.'))
        require(entries[0]['version'] == (major << 16 | minor << 8 | patch), 'Wrong AU version')
    if fmt == 'Standalone' and product == 'ErraSynthFX':
        require(info.get('NSMicrophoneUsageDescription'), 'Missing FX audio input description')
    if fmt == 'VST3':
        audio = vst3_audio_class(bundle)
        require(category in audio['Sub Categories'], 'Wrong VST3 class')
        require(audio['Name'] == name and audio['Version'] == version, 'Wrong VST3 identity')
        print('VST3 class', audio['CID'], audio['Sub Categories'])
    print(name, fmt, identifier, version, 'AU tuple' if fmt == 'AU' else '', (kind, code, 'Erra') if fmt == 'AU' else '')
    return bundle / 'Contents/MacOS' / info['CFBundleExecutable']


def uuids(path):
    result = run('dwarfdump', '--uuid', path, capture=True)
    return set(re.findall(r'UUID: ([0-9a-fA-F-]+) \(([^)]+)\)', result))


def module_kit(dest):
    # Reuse the product inventory, with no npm cache or network dependency.
    import importlib.util
    spec = importlib.util.spec_from_file_location('erra_module_kit', SRC / 'tools/pack_module_kit.py')
    kit = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(kit)
    kit.pack(dest)
    check_tree(dest, {target: sha(SRC / source) for source, target in kit.files()}, exact=True)


def bridge(bundle, product, check=False):
    dest = bundle / 'Contents/Resources/AgentBridge'
    if product == 'ErraSynth':
        run(sys.executable, '-I', '-B', SRC / 'tools/pack_agent_bridge.py',
            *(['--check'] if check else []), dest)
    else:
        require(not os.path.lexists(dest), 'Unexpected Bridge in FX')


def package_name(version, archs):
    require(archs in (['arm64'], ['x86_64'], ['arm64', 'x86_64']), 'Bad package architecture')
    require(re.fullmatch(r'[0-9]+\.[0-9]+\.[0-9]+', version), 'Bad package version')
    return 'ErraSynth-' + version + '-macOS-' + (archs[0] if len(archs) == 1 else 'universal')


def stage(work, cfg, products, formats, archs, version, revision):
    out = work / package_name(version, archs)
    symbols = work / 'symbols'
    out.mkdir()
    symbols.mkdir()
    for product in products:
        name = PRODUCTS[product][0]
        for fmt in formats:
            leaf = name + '.' + FORMATS[fmt]
            source = work / 'build' / (product + '_artefacts') / cfg / fmt / leaf
            bundle = out / leaf
            run('ditto', source, bundle)
            exe = check_info(bundle, product, fmt, version)
            require(exe.is_file() and set(run('lipo', '-archs', exe, capture=True).split()) == set(archs),
                    'Wrong executable slices: ' + leaf)
            run('otool', '-L', exe)
            run('xcrun', 'vtool', '-show-build', exe)
            for folder, target in [('faust/out', 'Modules'), ('resources/mascots', 'mascots')]:
                dest = bundle / 'Contents/Resources' / target
                shutil.copytree(SRC / folder, dest)
                check_tree(dest, {f.relative_to(SRC / folder).as_posix(): sha(f)
                                  for f in (SRC / folder).rglob('*') if f.is_file()}, exact=True)
            module_kit(bundle / 'Contents/Resources/ModuleKit')
            bridge(bundle, product)
            if cfg != 'Release':
                sym = symbols / (leaf + '.dSYM')
                run('dsymutil', exe, '-o', sym)
                ids = uuids(exe)
                require(len(ids) == len(archs) and ids == uuids(sym), 'Mismatched dSYM: ' + leaf)
            else:
                uuids(exe)
            # Only our local staging copies. No developer identity or credentials.
            run('codesign', '--force', '--sign', '-', '--timestamp=none', bundle)
            run('codesign', '--verify', '--strict', '--verbose=2', bundle)
    shutil.copytree(SRC / 'docs/mac-licences', out / 'licences/mac-licences')
    for rel in ('LICENSE', 'LICENSE-AGPL-3.0.txt', 'NOTICE.md', 'resources/fonts/OFL.txt',
                'resources/fonts/Apache-2.0.txt',
                'third_party/wasmtime/LICENSE', 'Source/third_party/zstd/LICENSE',
                'Source/third_party/zstd/ZSTD_LICENSE', '../JUCE/LICENSE.md', '../vital-src/LICENSE',
                '../vital-src/third_party/concurrentqueue/LICENSE.md', '../vital-src/third_party/kissfft/COPYING',
                '../vital-src/third_party/kissfft/LICENSES/BSD-3-Clause',
                '../vital-src/third_party/kissfft/LICENSES/Unlicense'):
        path = (SRC / rel).resolve()
        target = out / 'licences' / path.relative_to(ROOT)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, target)
    manifest = ROOT / 'manifest.json'
    meta = json.loads(manifest.read_bytes())
    commit = os.environ.get('ERRA_VERIFIED_MAC_COMMIT', '')
    require(not commit or re.fullmatch('[0-9a-f]{40}', commit), 'Invalid CI revision')
    (out / 'VERSION.txt').write_text(
        f'ErraSynth {version} macOS experimental preview / 实验版\n'
        f'Architecture: {", ".join(archs)}\nConfiguration: {cfg}\n'
        f'Products: {", ".join(products)}\nFormats: {", ".join(formats)}\n'
        f'Base: {meta["base"]}\nProduct tree: {meta["tree"]}\nSnapshot: {revision}\n'
        f'Manifest SHA256: {sha(manifest)}\nBuild commit: {commit or "local source kit"}\n'
        'Ad hoc signed, not notarized. Basic Pitch unavailable.\n', encoding='utf8')
    (out / 'README.txt').write_text(
        'ErraSynth ' + version + ' macOS / ' + ', '.join(archs) + '\n'
        '实验版，临时签名，未公证。遇到系统阻止请停止并保留安全设置。先用空白工程。\n'
        '保留完整插件包。乐器内含 Python Bridge 1.15.2，需另有 Python 3.10+。FX 不重复附带。\n'
        '不含音频转 MIDI、Windows 离线草稿或个人技能安装器。\n'
        'AU 仅检查元数据，未验证真实宿主或硬件。更新提示按本机架构打开官网，不会自动安装。\n'
        '可选的 1,616 项 Sessions 音色库需另行下载，已有完整库可直接沿用。https://errasynth.pages.dev/zh/#sessions\n'
        '在 AI → External Agent 用 COPY PROMPT 让同机同账户的助手先只读核对实例 ID、类型和版本。\n'
        '可选 COPY MCP CONFIG。FX 可先经乐器配置 MCP，再从目标 FX 复制提示。重开实例后重新复制。\n'
        'Experimental, ad hoc signed, not notarized. Stop if blocked. Keep bundles intact.\n'
        'Test in an empty project. Remove only the test copies to uninstall.\n'
        'Use the .app directly. VST3 and AU user locations are ~/Library/Audio/Plug-Ins/VST3/ '
        'and ~/Library/Audio/Plug-Ins/Components/. Do not overwrite existing installations.\n'
        'The instrument includes Python Bridge 1.15.2. Use Python 3.10+ with -I -B and the absolute '
        'path to Contents/Resources/AgentBridge/tools/errasynth_mcp.py followed by --version. '
        'The panel checks /opt/homebrew/bin/python3, /usr/local/bin/python3, then /usr/bin/python3. '
        'Check that the chosen interpreter runs --version. An Apple command line tools stub may be unavailable. '
        'If needed, use a working Python 3.10+ absolute path in the client. Keep -I -B -X utf8. '
        'Use --discover only for your own local instances. Do not share its output.\n'
        'No duplicate bridge in FX, transcription, Windows draft worker or skill registration.\n'
        'AU metadata only. Real DAWs and hardware remain unverified. Updates open the page for your architecture.\n'
        'The optional 1,616 Sessions presets are separate. Reuse your existing library or visit https://errasynth.pages.dev/#sessions\n'
        'In AI → External Agent choose COPY PROMPT. Have a trusted assistant on the same computer and account '
        'confirm the instance ID, type and version before editing. COPY MCP CONFIG is optional. For FX, configure '
        'the instrument Bridge and copy the target FX prompt. Copy again after reopening.\n'
        'See licences/ and the matching source archive for this build.\n', encoding='utf8')
    run('ditto', '-c', '-k', '--norsrc', '--noextattr', '--noacl', '--keepParent', out, work / (out.name + '.zip'))
    print('Internal staging:', out)


def verify_installed(stage_dir, version):
    # Compare a chosen test build to the current user's copies, without installing anything.
    for product, (name, *_) in PRODUCTS.items():
        for fmt, subdir in [('VST3', 'VST3'), ('AU', 'Components')]:
            leaf = name + '.' + FORMATS[fmt]
            expected = stage_dir / leaf
            actual = Path.home() / 'Library/Audio/Plug-Ins' / subdir / leaf
            require(expected.is_dir() and actual.is_dir(), 'Missing staged or installed ' + leaf)
            check_info(actual, product, fmt, version)
            bridge(actual, product, check=True)
            check_tree(actual, {p.relative_to(expected).as_posix(): sha(p)
                                for p in expected.rglob('*') if p.is_file()}, exact=True)
            run('codesign', '--verify', '--strict', '--verbose=2', actual)
            system = Path('/Library/Audio/Plug-Ins') / subdir / leaf
            require(not system.exists(), 'Duplicate system plugin: ' + str(system))


PHASES = ('bootstrap', 'manifest', 'toolchain', 'source', 'simd', 'dependency', 'configure', 'build', 'staging',
          'probes', 'installed_plugins', 'host_scan', 'auval')


class Report:
    """One local report per invocation. A DAW scan is always a separate manual observation."""
    def __init__(self, work):
        self.path = work / 'report/summary.json'
        self.active = None
        self.data = dict(schema=1, system=platform.system(), os_version=platform.mac_ver()[0],
                         machine=platform.machine(), python=platform.python_version(),
                         stages=dict.fromkeys(PHASES, 'not_run'), au_results={}, result='running')
        self.data['stages']['host_scan'] = 'manual_pending'

    def write(self):
        temp = self.path.with_suffix('.tmp')
        temp.write_text(json.dumps(self.data, indent=2) + '\n', encoding='utf8')
        temp.replace(self.path)

    def step(self, key):
        if self.active:
            self.data['stages'][self.active] = 'passed'
        self.active = key
        if key:
            self.data['stages'][key] = 'running'
            print('---', key, '---')
        self.write()

    def finish(self, exc):
        if exc is None:
            self.step(None)
            self.data['result'] = 'passed'
        else:
            self.data.update(result='failed', failed_stage=self.active, error_type=type(exc).__name__)
            self.data['stages'][self.active] = 'failed'
            if isinstance(exc, (subprocess.CalledProcessError, subprocess.TimeoutExpired)):
                self.data['command'] = Path(exc.cmd[0]).name
                self.data['returncode'] = getattr(exc, 'returncode', None)
            elif isinstance(exc, FileNotFoundError) and exc.filename:
                self.data['missing'] = Path(exc.filename).name
            elif isinstance(exc, RuntimeError):
                self.data['reason'] = str(exc).replace(str(ROOT), '<kit>').replace(str(Path.home()), '<home>')[:240]
        self.write()
        print('Summary:', self.data['result'], self.data.get('failed_stage', ''), self.path)


def probe_environment(folder):
    folder.mkdir()
    env = dict(os.environ, ERRA_SYNTH_UPDATE_URL=str(folder / 'offline.json'),
               ERRA_AI_SESSION_DIR=str(folder / 'sessions'))
    for tag in ('SETTINGS', 'CONTENT', 'VITAL', 'SERUM', 'SERUM2'):
        child = folder / tag
        child.mkdir()
        env['ERRA_SYNTH_' + tag + '_DIR'] = str(child)
    for name in ('ERRA_SYNTH_SHARED_SAMPLES', 'ERRA_SYNTH_EXPERIMENTAL_BANKS', 'ERRA_DRAFT_PROFILE'):
        env.pop(name, None)
    return env


def live_demo(work, binary):
    # This test writes presets in its working directory. Never run in a user library.
    folder = work / 'live-demo'
    env = probe_environment(folder)
    env.update(ERRA_LIVE_TEST='private', HOME=str(folder), ERRA_SYNTH_SETTINGS_DIR=str(folder / 'settings'))
    log = work / 'report/live-demo.log'
    with log.open('wb') as out:
        subprocess.run([binary], check=True, env=env, cwd=folder, timeout=600,
                       stdout=out, stderr=subprocess.STDOUT)
    lines = log.read_text(encoding='utf8', errors='replace').splitlines()
    for marker in ('PASS concurrent project restore and UI stop x12',
                   'PASS two instances and idle worker reclamation',
                   'PASS same-key host, CC64 and keyboard', 'PASS live demo'):
        require(lines.count(marker) == 1, 'Live DEMO missing or repeated: ' + marker)
    print('PASS live DEMO regression', flush=True)


def reliability(work, binary):
    for mode, flags in [('default', {}), ('off', {'ERRA_SYNTH_SHARED_SAMPLES': '0'}),
                        ('expand', {'ERRA_SYNTH_EXPERIMENTAL_BANKS': '1'})]:
        folder = work / ('test-' + mode)
        env = probe_environment(folder)
        env.update(flags)
        log = work / 'report' / ('reliability-' + mode + '.log')
        print('Running', log.name, flush=True)
        with log.open('wb') as out:
            subprocess.run([binary], check=True, env=env, cwd=folder, timeout=900,
                           stdout=out, stderr=subprocess.STDOUT)
        lines = log.read_text(encoding='utf8', errors='replace').splitlines()
        for key in ('explicitly unshared zones' if mode == 'off' else 'shared zone identity',
                    'shared stereo undo', 'shared PCM lifetime', 'nested readers', 'full retirement set',
                    'four concurrent bank readers', 'MPE master CC123 releases host probe and zone members',
                    'independent macro automation'):
            require(any(line.startswith('PASS ' + key) for line in lines), mode + ' missing ' + key)
        print('PASS reliability', mode, sum(line.startswith('PASS ') for line in lines), flush=True)


def main():
    work = Path(sys.argv[1]).resolve()
    report = Report(work)
    (work / 'report/host-scan.txt').write_text(
        'MANUAL ONLY. Fill one copy per DAW/format. Never include tokens or customer project names.\n'
        'DAW + version / process architecture = \nProduct / format / version / bundle ID or CID = \n'
        'Loaded path (redact user) = \nScan result = not_run\nEditor + audio + project reopen = not_run\n'
        'Sample rate / buffer = \nFirst failure and steps = \n', encoding='utf8')
    report.step('bootstrap')
    try:
        execute(report)
    except BaseException as exc:
        report.finish(None if isinstance(exc, SystemExit) and exc.code == 0 else exc)
        raise
    report.finish(None)


def execute(report):
    work = Path(sys.argv[1]).resolve()
    parser = argparse.ArgumentParser()
    parser.add_argument('--config', choices=['Release', 'RelWithDebInfo', 'Debug'], default='Release')
    parser.add_argument('--verify', action='store_true', help='offline source checks only')
    parser.add_argument('--fetch', action='store_true', help='allow missing Wasmtime archives from upstream GitHub')
    parser.add_argument('--jobs', type=int, default=3)
    parser.add_argument('--universal', action='store_true')
    parser.add_argument('--live-demo', action='store_true', help='run just the live DEMO regression after the build')
    parser.add_argument('--probes', action='store_true', help='run preset and offline synth tests on a test account')
    parser.add_argument('--installed', type=Path, metavar='EXTRACTED', help='compare four user plug-ins to the extracted folder and exit')
    parser.add_argument('--auval', action='store_true', help='validate both already installed test AUs only')
    parser.add_argument('--fx', '--with-fx', action='store_true', help='include FX')
    parser.add_argument('--all-formats', action='store_true', help='also build VST3 and AU')
    parser.add_argument('--build-only', action='store_true', help='skip staging and signing')
    args = parser.parse_args(sys.argv[2:])
    require(sys.version_info >= (3, 10), 'Python 3.10+ required')
    print('Python', platform.python_version(), args)
    if args.live_demo and (args.verify or args.installed or args.auval or args.probes):
        parser.error('--live-demo is a build option and already included with --probes')
    if (args.installed or args.auval) and (args.fx or args.fetch or args.universal or args.probes or args.all_formats or args.build_only):
        parser.error('Do not mix an installation check with a build')
    if args.verify and (args.installed or args.auval or args.probes or args.fetch or args.fx or args.universal or args.all_formats or args.build_only):
        parser.error('--verify is an offline-only operation')
    report.data.update(mode='verify' if args.verify else 'installed' if args.installed or args.auval else 'build',
                       config=args.config, universal=args.universal, fetch_allowed=args.fetch)
    report.step('manifest')
    print('Manifest SHA256', sha(ROOT / 'manifest.json'))
    metadata = json.loads((ROOT / 'manifest.json').read_text(encoding='utf8'))
    report.data.update(base=metadata['base'], version=metadata['version'], manifest_sha256=sha(ROOT / 'manifest.json'))
    print('Source', metadata['base'], 'JUCE', metadata['juce'], 'version', metadata['version'])
    if args.verify:
        report.step('source')
        prepare(work)
        module_kit(work / 'ModuleKit')
        test = work / '离线 Bridge.app'
        bridge(test, 'ErraSynth')
        bridge(test, 'ErraSynth', check=True)
        entry = test / 'Contents/Resources/AgentBridge/tools/errasynth_mcp.py'
        run(sys.executable, '-I', '-B', entry, '--version', cwd=work)
        bridge(work / 'ErraSynth FX.app', 'ErraSynthFX')
        print('OFFLINE SOURCE CHECK PASSED')
        return
    report.step('toolchain')
    require(sys.platform == 'darwin', 'A Mac is required for this step. Use --verify for offline checks.')
    if args.installed:
        report.step('installed_plugins')
        verify_installed(args.installed, json.loads((ROOT / 'manifest.json').read_text(encoding='utf8'))['version'])
        if not args.auval:
            return
    if args.auval:
        report.step('auval')
        failed = []
        for name, _, kind, code, _ in PRODUCTS.values():
            try:
                run('auval', '-v', kind, code, 'Erra', timeout=180)
                report.data['au_results'][name] = 'passed'
            except (subprocess.CalledProcessError, subprocess.TimeoutExpired) as exc:
                report.data['au_results'][name] = 'timeout' if isinstance(exc, subprocess.TimeoutExpired) else exc.returncode
                failed.append(name)
        require(not failed, 'AU validation failed: ' + str(failed))
        return
    require(args.jobs > 0, 'Invalid job count')
    machine = platform.machine()
    require(machine in ('arm64', 'x86_64'), 'Unsupported architecture')
    if machine == 'x86_64':
        require(subprocess.run(['sysctl', '-in', 'sysctl.proc_translated'], capture_output=True,
                               text=True).stdout.strip() != '1', 'Run a native shell and native Python')
    archs = ['arm64', 'x86_64'] if args.universal else [machine]
    for command in (['xcode-select', '-p'], ['xcrun', '--sdk', 'macosx', '--show-sdk-version'],
                    ['xcrun', 'clang++', '--version'], ['cmake', '--version'], ['ninja', '--version']):
        run(*command)
    report.data['architectures'] = archs
    report.step('source')
    m, rev = prepare(work)
    report.step('simd')
    smoke = work / 'simd'
    run('xcrun', 'clang++', '-std=c++17', '-O2', '-mmacosx-version-min=13.0',
        *[flag for arch in archs for flag in ('-arch', arch)],
        '-I', work / 'vital/src/synthesis/framework', SRC / 'scripts/mac_simd.cpp', '-o', smoke)
    run(smoke)
    report.step('dependency')
    lib = wasmtime(work, archs, args.fetch)
    products = list(PRODUCTS) if args.fx else ['ErraSynth']
    formats = list(FORMATS) if args.all_formats or args.fx else ['Standalone']
    report.data.update(products=products, formats=formats, wasmtime=WT)
    report.step('configure')
    build = work / 'build'
    os.environ['GIT_CEILING_DIRECTORIES'] = str(ROOT)
    os.environ.update(CMAKE_BUILD_PARALLEL_LEVEL=str(args.jobs), PYTHONDONTWRITEBYTECODE='1')
    run('cmake', '-G', 'Ninja', '-S', SRC, '-B', build,
        '-DCMAKE_BUILD_TYPE=' + args.config, '-DCMAKE_OSX_ARCHITECTURES=' + ';'.join(archs),
        '-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
        '-DJUCE_PATH:PATH=' + str(ROOT / 'JUCE'), '-DVITAL_SRC:PATH=' + str(work / 'vital'),
        '-DERRA_FX_PROBE=' + ('ON' if args.probes and args.fx else 'OFF'),
        '-DERRA_MAC_PINNED_TREE=' + ('ON' if re.fullmatch('[0-9a-f]{40}', m['tree']) else 'OFF'),
        '-DERRA_MAC_REVISION=' + rev, '-DERRA_WASMTIME_LIB:FILEPATH=' + str(lib),
        '-DPython3_EXECUTABLE=' + sys.executable, '-DERRA_FX_PLUGIN=' + ('ON' if args.fx else 'OFF'))
    stamp = build / 'generated/erra_build_stamp.h'
    print(stamp.read_text().split('#pragma once')[-1])
    require(rev in stamp.read_text(), 'Wrong build stamp')
    shutil.copyfile(stamp, work / 'report/erra_build_stamp.h')
    report.step('build')
    for product in products:
        for fmt in formats:
            report.data['target'] = product + '_' + fmt
            report.write()
            run('cmake', '--build', build, '--parallel', str(args.jobs), '--target', product + '_' + fmt)
    report.data.pop('target', None)
    if not args.build_only:
        report.step('staging')
        stage(work, args.config, products, formats, archs, m['version'], rev)
    if args.probes or args.live_demo:
        report.step('probes')
        run('cmake', '--build', build, '--parallel', str(args.jobs), '--target', 'ErraLiveDemoTest')
        live_demo(work, build / 'ErraLiveDemoTest')
    if args.probes:
        env = probe_environment(work / 'probe-profile')
        run('cmake', '--build', build, '--parallel', str(args.jobs), '--target',
            'ErraPresetAssetsProbe', 'ErraOfflineProbe', 'ErraFactoryProbe', 'ErraReliabilityTest', 'ErraAgentProbe',
            'ErraUpdateCheckProbe')
        feed = work / 'version-test.json'
        feed.write_text(json.dumps(dict(version=m['version'], platform='macos-' + platform.machine())), encoding='utf8')
        updates = dict(env)
        updates.pop('ERRA_SYNTH_UPDATE_URL', None)
        run(build / 'ErraUpdateCheckProbe', feed.name, cwd=work, env=updates, timeout=60)
        print('PASS offline native update channel ' + platform.machine(), flush=True)
        run(build / 'ErraAgentProbe', '--posix-agent', cwd=work, env=env, timeout=60)
        reliability(work, build / 'ErraReliabilityTest')
        modules = (SRC / 'faust/out' if args.build_only else
                   work / package_name(m['version'], archs) / 'ErraSynth.app/Contents/Resources/Modules')
        run(build / 'ErraFactoryProbe', modules, cwd=work, env=env, timeout=180)
        run(build / 'ErraPresetAssetsProbe', cwd=work, env=env, timeout=180)
        run(build / 'ErraOfflineProbe', '--candidate', cwd=work, env=env, timeout=180)
        run(build / 'ErraOfflineProbe', cwd=work, env=env, timeout=180)
        if args.fx:
            run('cmake', '--build', build, '--parallel', str(args.jobs), '--target', 'ErraFxProbe')
            run(build / 'ErraFxProbe', cwd=work, env=env, timeout=180)
            run('cmake', '--build', build, '--parallel', str(args.jobs), '--target', 'ErraFxStreamTest')
            run(build / 'ErraFxStreamTest', cwd=work, env=env, timeout=180)


if __name__ == '__main__':
    main()
