"""Checks for one disposable native Mac job. No plugin registration or installation."""
import contextlib
import hashlib
import io
import itertools
import json
import math
import os
import re
import struct
import subprocess as sp
import sys
from pathlib import Path

CIDS = {'ErraSynth': 'ABCDEF019182FAEB457272614F70736E',
        'ErraSynthFX': 'ABCDEF019182FAEB457272614F706678'}
STAGES = ('bootstrap', 'manifest', 'toolchain', 'source', 'simd', 'dependency', 'configure', 'build', 'staging', 'probes')


def need(ok, reason):
    if not ok:
        raise SystemExit(reason)


def cmake_diagnostics(lines, known):
    # CMake wraps the reason below the location. Always rebuild the public
    # message from fixed labels and reviewed basenames, never the raw text.
    kinds = (
        ('lacks livedemoaccess', 'Vital LiveDemoAccess guard'),
        ('missing vital header', 'Vital missing header'),
        ('outdated audio reset support', 'Vital hardReset guard'),
        ('stale vital mpe', 'Vital MPE zone guard'),
        ('vital fork lacks', 'Vital API guard'),
        ('vital fork needs', 'Vital API guard'),
        ('missing or outdated vital', 'Vital bank guard'),
        ('stale juce', 'JUCE patch guard'),
        ('missing juce', 'JUCE patch guard'),
        ('wasmtime static library not found', 'Wasmtime archive missing'),
        ('failed to configure juceaide', 'juceaide configure'),
        ('failed to build juceaide', 'juceaide build'),
        ('python 3 is required', 'Python missing'),
        ('cannot find source file', 'missing source'),
        ('could not find icon', 'missing icon'),
        ('does not exist', 'missing input'),
        ('failed to open', 'unreadable input'),
        ('no sources given', 'no target sources'),
        ('target was not found', 'missing target'),
        ('is not built by this project', 'unknown target'),
        ('unknown cmake command', 'unknown command'),
        ('invalid macos snapshot', 'revision guard'),
        ('sdk', 'SDK configuration'),
        ('compiler', 'compiler configuration'),
        ('parse error', 'parse error'),
    )
    def public_name(path):
        name = path.replace('\\', '/').rsplit('/', 1)[-1]
        return name if name in known and re.fullmatch(r'[a-zA-Z0-9_.+-]{1,80}', name) else ''

    pending = None
    for raw in itertools.chain(lines, ('',)):
        text = raw.strip()
        if pending is not None and raw[:1].isspace() and text and not text.startswith('CMake Error'):
            if len(pending[1]) < 6:
                pending[1].append(text[:400])
            continue
        if pending is not None:
            place, parts = pending
            reason = ' '.join(parts)
            category = next((label for key, label in kinds if key in reason.lower()), 'configuration failed')
            files = []
            for word in re.findall(r'[\w.+-]+\.(?:cpp|c|mm|hpp|h|cmake|txt|png|json|py|ttf|otf|a)\b', reason):
                name = public_name(word)
                if name and name not in files:
                    files.append(name)
            yield 'CMake ' + place + ' ' + category + ''.join(' ' + n for n in files[:2]), None
            pending = None
        if text.startswith('CMake Error'):
            match = re.match(r'CMake Error (?:at|in) (.+?):([0-9]{1,6})(?:\s|:)', text)
            name = public_name(match[1]) if match else ''
            place = name + ':' + match[2] if name else 'unlocated'
            pending = (place, [text.split('):', 1)[-1][:400]] if '):' in text else [])
        else:
            yield None, raw


def diagnostics(lines, known):
    # Never echo a log line, compiler argument, quoted symbol, path or environment variable.
    # Emit a fixed category with an optional source name from our reviewed manifest.
    emitted = set()
    for public, line in cmake_diagnostics(lines, known):
        if public:
            if public not in emitted:
                print('Mac error', public, flush=True)
                emitted.add(public)
            if len(emitted) >= 8:
                break
            continue
        line = line.strip()
        match = re.fullmatch(r'(.*):([0-9]{1,6}):([0-9]{1,5}): (?:fatal )?error: (.*)', line)
        location = ''
        if match:
            file = Path(match[1]).name
            if file in known and re.fullmatch(r'[a-zA-Z0-9_.+-]{1,80}', file):
                location = ' ' + file + ':' + match[2] + ':' + match[3]
        elif not re.match(r'^(?:CMake Error|ld:|Undefined symbols|duplicate symbol |FAIL [0-9]+|RuntimeError:|'
                          r'fatal error:|ninja: error|error:|FAILED:)', line):
            continue
        category = 'compiler error' if match else 'build failure'
        for phrase in ('file not found', 'no such file', 'no matching', 'no member named', 'undeclared identifier',
                       'cannot initialize', 'incompatible', 'ambiguous', 'static assertion', 'undefined symbols',
                       'duplicate symbol', 'library not found', 'framework not found', 'linker command failed',
                       'cmake error', 'ninja: error', 'runtimeerror:', 'fatal error:'):
            if phrase in line.lower():
                category = phrase.rstrip(':')
                break
        failure = re.match(r'^FAIL ([0-9]{1,6})\b', line)
        if failure:
            category = 'probe assertion line ' + failure[1]
        message = category + location
        if message not in emitted:
            print('Mac error', message, flush=True)
            emitted.add(message)
        if len(emitted) >= 8:
            break


def probe_diagnostics(work):
    # Only report enums and bounded counters from this disposable run.
    folder = work / 'report'
    src = folder / 'summary.json'
    if not src.is_file() or src.is_symlink():
        return
    meta = json.loads(src.read_bytes())
    if meta.get('failed_stage') != 'probes':
        return
    names = ('cmake', 'ErraLiveDemoTest', 'ErraAgentProbe', 'ErraFactoryProbe', 'ErraOfflineProbe',
             'ErraFxProbe', 'ErraFxStreamTest', 'ErraUpdateCheckProbe', 'ErraPresetAssetsProbe', 'ErraReliabilityTest')
    types = ('CalledProcessError', 'RuntimeError', 'TimeoutExpired', 'FileNotFoundError', 'OSError')
    kind = next((k for k in types if meta.get('error_type') == k), 'other')
    command = next((k for k in names if meta.get('command') == k), 'unknown')
    code = meta.get('returncode')
    print('Mac probe', command, kind, code if type(code) is int and -256 <= code <= 256 else 'unknown', flush=True)
    for key in ('live-demo', 'reliability-default', 'reliability-off', 'reliability-expand'):
        path = folder / (key + '.log')
        if not path.is_file() or path.is_symlink():
            continue
        rows = path.read_text(encoding='utf8', errors='replace').splitlines()
        frames = [re.fullmatch(r'pitch rows=(\d{1,4})/(\d{1,4}) row=(\d{1,4}) y=(-?\d{1,6}) height=(\d{1,5})', s) for s in rows]
        valid = [m.groups() for m in frames if m]
        print('Mac probe', key, 'checks', sum(x.startswith('PASS ') for x in rows),
              'rows', len(valid), 'last', *(valid[-1] if valid else ['none']), flush=True)
        for keyword in ('SIGABRT', 'SIGSEGV', 'uncaught exception', 'Assertion failed', 'libc++abi',
                        'bad_alloc', 'bad_cast', 'NSInvalidArgumentException', 'EXC_BAD_ACCESS',
                        'mutex lock failed', 'std::system_error', 'Invalid argument', 'std::__1::system_error'):
            if any(keyword in x for x in rows):
                print('Mac probe', key, keyword, flush=True)


def failure(work, known):
    probe_diagnostics(work)
    for name in ('build.log', 'live-demo.log', 'reliability-default.log',
                 'reliability-off.log', 'reliability-expand.log'):
        file = work / 'report' / name
        if file.is_file() and not file.is_symlink():
            with file.open(encoding='utf8', errors='replace') as log:
                diagnostics(log, known)


def macho(data, fmt, arch):
    expected = {'arm64': (0x0100000c, 0), 'x86_64': (0x01000007, 3)}[arch]
    need(len(data) >= 32, 'Truncated Mach-O')
    magic, cpu, subtype, kind, count, size = struct.unpack_from('<6I', data)
    need(magic == 0xfeedfacf and (cpu, subtype & 0xffffff) == expected,
         'Expected a single generic Mach-O for ' + arch)
    need(kind == (2 if fmt == 'Standalone' else 8), 'Wrong Mach-O file type')
    pos, limit = 32, 32 + size
    need(limit <= len(data) and count <= size // 8, 'Wrong load command area')
    versions = []
    signature = False
    for _ in range(count):
        need(pos + 8 <= limit, 'Truncated load command')
        cmd, length = struct.unpack_from('<2I', data, pos)
        need(length >= 8 and length % 8 == 0 and pos + length <= limit, 'Invalid load command')
        if cmd == 0x32:
            need(length >= 24, 'Truncated build version')
            platform, minimum = struct.unpack_from('<2I', data, pos + 8)
            need(platform == 1, 'Unexpected Apple platform')
            versions.append(minimum)
        elif cmd == 0x24:
            need(length >= 16, 'Truncated deployment target')
            versions.append(struct.unpack_from('<I', data, pos + 8)[0])
        elif cmd == 0x1d:
            need(length >= 16 and not signature, 'Bad signature command')
            start, amount = struct.unpack_from('<2I', data, pos + 8)
            need(amount and start >= limit and start + amount <= len(data), 'Bad signature range')
            signature = True
        pos += length
    need(pos == limit and versions == [13 << 16], 'Expected macOS 13.0 deployment target')
    return signature


def inspect_executable(exe, fmt, arch):
    need(exe.is_file() and os.access(exe, os.X_OK) and not exe.is_symlink(), 'Missing executable')
    data = exe.read_bytes()
    has_signature = macho(data, fmt, arch)
    slices = sp.run(['lipo', '-archs', exe], capture_output=True, timeout=30)
    need(slices.returncode == 0 and slices.stdout.split() == [arch.encode()], 'Unexpected lipo slices')
    if has_signature:
        # Read-only display. The JUCE build may have used a local ad-hoc signature.
        details = sp.run(['/usr/bin/codesign', '--display', '--verbose=2', exe], capture_output=True, timeout=30)
        fields = (details.stdout + details.stderr).splitlines()
        need(details.returncode == 0 and b'Signature=adhoc' in fields and not any(
            line.startswith(b'Authority=') or (line.startswith(b'TeamIdentifier=') and line != b'TeamIdentifier=not set')
            for line in fields), 'Unexpected signing identity')
    return hashlib.sha256(data).hexdigest(), 'adhoc' if has_signature else 'unsigned'


def bundles(work, mac, arch, extracted=None):
    found = {}
    for product in CIDS:
        name, identifier, kind, subtype, _ = mac.PRODUCTS[product]
        for fmt, ext in mac.FORMATS.items():
            print('Inspecting', product, fmt, flush=True)
            bundle = work / 'build' / (product + '_artefacts') / 'Release' / fmt / (name + '.' + ext)
            if extracted is not None:
                bundle = extracted / (name + '.' + ext)
            need(bundle.is_dir() and not bundle.is_symlink() and bundle.resolve().is_relative_to(work.resolve()),
                 'Missing or external bundle')
            with contextlib.redirect_stdout(io.StringIO()):
                exe = mac.check_info(bundle, product, fmt, '0.4.32')
            need(exe.resolve().is_relative_to(bundle.resolve()), 'External executable')
            digest, signing = inspect_executable(exe, fmt, arch)
            need(signing == 'adhoc', 'Expected an ad hoc signed product')
            extra = ''
            if fmt == 'VST3':
                need(mac.vst3_audio_class(bundle)['CID'].upper() == CIDS[product], 'Unexpected VST3 CID')
                extra = CIDS[product]
            if fmt == 'AU':
                extra = '/'.join((kind, subtype, 'Erra'))
            found[(product, fmt)] = bundle
            print('PASS', product, fmt, identifier, extra, arch, 'macOS 13.0', signing, 'SHA256', digest, flush=True)
    need(len(found) == 6, 'Expected six bundles')
    return found


def validate_report(work, summary, lock, arch):
    need(summary['result'] == 'passed' and summary['manifest_sha256'] == lock
         and summary['version'] == '0.4.32' and summary['base'] == '999d48beaf11354d5b67d21aeb8072294ba9ea2a'
         and summary['system'] == 'Darwin' and summary['machine'] == arch
         and summary['architectures'] == [arch] and summary['config'] == 'Release'
         and summary['products'] == ['ErraSynth', 'ErraSynthFX']
         and summary['formats'] == ['Standalone', 'VST3', 'AU']
         and all(summary['stages'][k] == 'passed' for k in STAGES)
         and all(summary['stages'][k] == 'not_run' for k in ('auval', 'installed_plugins'))
         and not summary['fetch_allowed'], 'Incomplete native six-format build')
    for name, markers in [
            ('build', ['arm64 NEON' if arch == 'arm64' else 'x86_64 SSE2', 'four-lane multiply/add PASS',
                       'PASS 6 factory modules x 3 sample rates x 3 block sizes: finite, non-silent stereo aggregate',
                       'PASS offline OSC1 candidate, restored tables and unchanged live state',
                       'P0 PASS - audio enters the effect chain and the effects engine is the linked one.',
                       'PASS two-sample bypass latency across odd blocks and host resets',
                       'PASS FX oversampling on prepare and project reload',
                       'PASS FX stream reset and uninterrupted tails',
                       'PASS offline native update channel ' + arch,
                       'PASS POSIX prompt, JSON, target identity and bundle paths']),
            ('live-demo', [
                'PASS editor key labels across all 128 MIDI notes and slice pad numbers',
                'PASS PROJECT pitch framing on replacement, resize and manual scroll',
                'PASS zone replacement undo, empty slot recall and real silence',
                'PASS AI sample undo restores tuning and pan and protects later edits',
                'PASS zone edit and direct Agent slice preserve PROJECT and the redo branch',
                'PASS WAV export retains the selected take, protects existing files and resolves concurrent writes',
                'PASS MIDI export preserves selected extensions, original bytes and previous drags',
                'PASS live REC ignores bounce, stops and restarts cleanly',
                'PASS Mist default and embedded skin without an external directory',
                'PASS PROJECT preview, swing, stop, seek, host and DEMO handover',
                'PASS PROJECT pitch framing on replacement, resize and manual scroll',
                'PASS same-key host, CC64 and keyboard',
                'PASS two instances and idle worker reclamation',
                'PASS concurrent project restore and UI stop x12',
                'PASS stop without further callbacks and immediate restart',
                'PASS manual stop across blocks, hard stop, pedal, input and bounce',
                'PASS stop, bypass, reprepare, stale, restore, offline isolation',
                'PASS MIDI loop bounds, swing, reverse retrigger, sole final EOT, no overwrite',
                'PASS PROJECT note and CC1 frame alignment, 24 rate/tempo/block combinations',
                'PASS PROJECT wheel clear/restore, recall, stale gesture, real takeover and stop',
                'PASS PROJECT CC1 exact clock, closed end, chase/loop, channel, bounds and malformed histories',
                'PASS pre-callback host automation, last-sample keyboard and CC1 zero, bypass, restart and mouse',
                'PASS PROJECT CC1 audio, host, hardware and UI writes, stop, reload, bypass, save and host-only',
                'PASS repeated vs changed tempo, note channel 2, controls on 16, wheel values intact',
                'PASS original MIDI bytes, per-channel CC1/bend counts, copy, cancel, stale action and notes only',
                'PASS asynchronous oversampling choice survives refresh and yields to later input',
                'PASS requested and active oversampling, clock without BPM, four choices, high sample rates',
                'PASS DEMO and PROJECT tempo labels, last host report, both languages, no edit',
                'PASS retired actions stay invalid across visibility changes and synchronous reopening',
                'PASS PROJECT save sessions, queued Return, posted callbacks, mouse and Escape',
                'PASS presets folder selection, fallback and no writes',
                'PASS format choice, collision check and native DEMO, CC1 and tags after save and reload',
                'PASS explicit copy, swing, retrigger, original SMF, unchanged preview/project, no overwrite',
                'PASS host restore and ordinary saves keep DEMO separate, explicit copy reloads and plays',
                'PASS empty, overlap, loop, velocity, 60 s boundary and density refusals',
                'PASS host BPM and portable multi-zone copy',
                'PASS standalone PROJECT takeover, byte-identical state',
                'PASS MPE master pedal, equal-pitch members',
                'PASS MPE upper master index 15 and independent member bend',
                'PASS live demo'])]:
        lines = (work / 'report' / (name + '.log')).read_text(encoding='utf8', errors='replace').splitlines()
        for marker in markers:
            need(lines.count(marker) == 1, 'Missing or duplicate ' + marker)
            print(marker, flush=True)


def render(work, kit, mac, files, known, arch):
    here = Path(__file__).resolve().parent
    build = work / 'intel-host'
    print('Mac stage VST3 host', flush=True)
    for cmd in (['cmake', '-S', here, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                 '-DCMAKE_OSX_ARCHITECTURES=' + arch, '-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0',
                 '-DJUCE_PATH:PATH=' + str(kit / 'JUCE')],
                ['cmake', '--build', build, '--parallel', '2', '--target', 'ErraIntelVst3Host']):
        result = sp.run(cmd, cwd=work, stdout=sp.PIPE, stderr=sp.STDOUT, timeout=1200)
        if result.returncode:
            diagnostics(result.stdout.decode('utf8', 'replace').splitlines(), known | {'main.cpp'})
            raise SystemExit('VST3 host build failed')
    host = build / 'ErraIntelVst3Host'
    inspect_executable(host, 'Standalone', arch)
    for product, test in (('ErraSynth', 'note'), ('ErraSynthFX', 'reverb')):
        print('Mac stage VST3', test, flush=True)
        profile = work / ('audio-' + test)
        env = mac.probe_environment(profile)
        env.update(HOME=str(profile), CFFIXED_USER_HOME=str(profile), ERRA_SYNTH_SPLASH='0')
        (profile / 'offline.json').write_text('{"version":"0.4.32"}', encoding='utf8')
        proc = sp.run([host, product, files[(product, 'VST3')]], cwd=profile, env=env,
                      capture_output=True, timeout=180)
        reason = {3: 'bundle', 4: 'class', 5: 'instance', 6: 'channels', 7: 'audio'}.get(proc.returncode, 'process')
        need(proc.returncode == 0, 'VST3 ' + test + ' failure at ' + reason)
        baseline, output = audio_result(proc.stdout.decode('utf8', 'replace'), test)
        print('PASS VST3', test, 'baseline RMS', baseline, 'output RMS', output, flush=True)

    import bridge_test
    bridge_test.run(host, files, mac, work)


def audio_result(text, test):
    pattern = r'^PASS VST3 ' + test + r' baseline=([0-9.e+-]{1,20}) output=([0-9.e+-]{1,20})$'
    values = re.findall(pattern, text, re.M)
    need(len(values) == 1, 'Missing or repeated VST3 audio evidence')
    baseline, output = map(float, values[0])
    need(math.isfinite(baseline) and math.isfinite(output) and baseline >= 0
         and output > max(1e-5, 10 * baseline), 'Silent, non-finite or unchanged VST3 audio')
    return baseline, output


def run(kit, lock, arch):
    manifest = json.loads((kit / 'manifest.json').read_bytes())
    known = {Path(n).name for group in ('source', 'engine') for n in manifest[group]}
    flags = ['--jobs', '2', '--fx', '--all-formats', '--probes']
    os.environ['NSUnbufferedIO'] = 'YES'
    print('Running', *flags, flush=True)
    with sp.Popen(['bash', 'build-macos.sh', *flags], cwd=kit, stdout=sp.PIPE, stderr=sp.STDOUT) as process:
        for line in process.stdout:
            stage = line.decode('utf8', 'replace').strip()
            if stage in ('--- ' + k + ' ---' for k in STAGES):
                print('Mac stage', stage[4:-4], flush=True)
    runs = list((kit / 'runs').glob('mac-*'))
    need(len(runs) == 1, 'Expected one native run')
    work = runs[0]
    if process.returncode:
        failure(work, known)
    summary = json.loads((work / 'report/summary.json').read_bytes())
    stage = summary.get('failed_stage')
    if process.returncode or summary.get('result') != 'passed':
        raise SystemExit('Mac failure at ' + (stage if stage in STAGES else 'bootstrap'))
    validate_report(work, summary, lock, arch)
    sys.path.insert(0, str(kit / 'opensynth/scripts'))
    import mac_build as mac
    import delivery
    folder, tested = delivery.unpack(work, mac, arch, lock)
    render(work, kit, mac, bundles(work, mac, arch, folder), known, arch)
    print('PASS extracted six bundles, two VST3 renders and instrument Bridge. AU metadata only. No device or DAW test.')
    return work, mac, tested
