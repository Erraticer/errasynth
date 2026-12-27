"""Checks for one disposable native Intel job. No plugin registration, installation or packaging."""
import contextlib
import hashlib
import io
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
STAGES = ('bootstrap', 'manifest', 'toolchain', 'source', 'simd', 'dependency', 'configure', 'build', 'probes')


def need(ok, reason):
    if not ok:
        raise SystemExit(reason)


def diagnostics(lines, known):
    # Never echo a log line, compiler argument, quoted symbol, path or environment variable.
    # Emit a fixed category with an optional source name from our reviewed manifest.
    emitted = set()
    for line in lines:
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
            print('Intel error', message, flush=True)
            emitted.add(message)
        if len(emitted) >= 8:
            break


def failure(work, known):
    for name in ('build.log', 'live-demo.log', 'reliability-default.log',
                 'reliability-off.log', 'reliability-expand.log'):
        file = work / 'report' / name
        if file.is_file() and not file.is_symlink():
            with file.open(encoding='utf8', errors='replace') as log:
                diagnostics(log, known)


def macho(data, fmt):
    # This job accepts one thin generic Intel slice only.
    need(len(data) >= 32, 'Truncated Mach-O')
    magic, cpu, subtype, kind, count, size = struct.unpack_from('<6I', data)
    need(magic == 0xfeedfacf and cpu == 0x01000007 and (subtype & 0xffffff) == 3,
         'Expected a single generic x86_64 Mach-O')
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


def inspect_executable(exe, fmt):
    need(exe.is_file() and os.access(exe, os.X_OK) and not exe.is_symlink(), 'Missing executable')
    data = exe.read_bytes()
    has_signature = macho(data, fmt)
    arch = sp.run(['lipo', '-archs', exe], capture_output=True, timeout=30)
    need(arch.returncode == 0 and arch.stdout.split() == [b'x86_64'], 'Unexpected lipo slices')
    if has_signature:
        # Read-only display. The JUCE build may have used a local ad-hoc signature.
        details = sp.run(['/usr/bin/codesign', '--display', '--verbose=2', exe], capture_output=True, timeout=30)
        fields = (details.stdout + details.stderr).splitlines()
        need(details.returncode == 0 and b'Signature=adhoc' in fields and not any(
            line.startswith(b'Authority=') or (line.startswith(b'TeamIdentifier=') and line != b'TeamIdentifier=not set')
            for line in fields), 'Unexpected signing identity')
    return hashlib.sha256(data).hexdigest(), 'adhoc' if has_signature else 'unsigned'


def bundles(work, mac):
    found = {}
    for product in CIDS:
        name, identifier, kind, subtype, _ = mac.PRODUCTS[product]
        for fmt, ext in mac.FORMATS.items():
            print('Inspecting', product, fmt, flush=True)
            bundle = work / 'build' / (product + '_artefacts') / 'Release' / fmt / (name + '.' + ext)
            need(bundle.is_dir() and not bundle.is_symlink() and bundle.resolve().is_relative_to(work.resolve()),
                 'Missing or external bundle')
            with contextlib.redirect_stdout(io.StringIO()):
                exe = mac.check_info(bundle, product, fmt, '0.4.25')
            need(exe.resolve().is_relative_to(bundle.resolve()), 'External executable')
            digest, signing = inspect_executable(exe, fmt)
            extra = ''
            if fmt == 'VST3':
                need(mac.vst3_audio_class(bundle)['CID'].upper() == CIDS[product], 'Unexpected VST3 CID')
                extra = CIDS[product]
            if fmt == 'AU':
                extra = '/'.join((kind, subtype, 'Erra'))
            found[(product, fmt)] = bundle
            print('PASS', product, fmt, identifier, extra, 'x86_64 macOS 13.0', signing, 'SHA256', digest, flush=True)
    need(len(found) == 6, 'Expected six bundles')
    return found


def validate_report(work, summary, lock):
    need(summary['result'] == 'passed' and summary['manifest_sha256'] == lock
         and summary['system'] == 'Darwin' and summary['machine'] == 'x86_64'
         and summary['architectures'] == ['x86_64'] and summary['config'] == 'Release'
         and summary['products'] == ['ErraSynth', 'ErraSynthFX']
         and summary['formats'] == ['Standalone', 'VST3', 'AU']
         and all(summary['stages'][k] == 'passed' for k in STAGES)
         and all(summary['stages'][k] == 'not_run' for k in ('staging', 'auval', 'installed_plugins'))
         and not summary['fetch_allowed'], 'Incomplete native six-format build')
    for name, markers in [
            ('build', ['x86_64 SSE2', 'four-lane multiply/add PASS',
                       'PASS 6 factory modules x 3 sample rates x 3 block sizes: finite, non-silent stereo aggregate',
                       'PASS offline OSC1 candidate, restored tables and unchanged live state',
                       'P0 PASS - audio enters the effect chain and the effects engine is the linked one.']),
            ('live-demo', [
                'PASS explicit copy, swing, retrigger, original SMF, unchanged preview/project, no overwrite',
                'PASS host restore and ordinary saves keep DEMO separate, explicit copy reloads and plays',
                'PASS empty, overlap, loop, velocity, 60 s boundary and density refusals',
                'PASS host BPM and portable multi-zone copy',
                'PASS MPE master pedal, equal-pitch members',
                'PASS MPE upper master index 15 and independent member bend',
                'PASS live demo'])]:
        lines = (work / 'report' / (name + '.log')).read_text(encoding='utf8', errors='replace').splitlines()
        for marker in markers:
            need(lines.count(marker) == 1, 'Missing or duplicate ' + marker)
            print(marker, flush=True)


def render(work, kit, mac, files, known):
    here = Path(__file__).resolve().parent
    build = work / 'intel-host'
    print('Intel stage VST3 host', flush=True)
    for cmd in (['cmake', '-S', here, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                 '-DCMAKE_OSX_ARCHITECTURES=x86_64', '-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0',
                 '-DJUCE_PATH:PATH=' + str(kit / 'JUCE')],
                ['cmake', '--build', build, '--parallel', '2', '--target', 'ErraIntelVst3Host']):
        result = sp.run(cmd, cwd=work, stdout=sp.PIPE, stderr=sp.STDOUT, timeout=1200)
        if result.returncode:
            diagnostics(result.stdout.decode('utf8', 'replace').splitlines(), known | {'main.cpp'})
            raise SystemExit('VST3 host build failed')
    host = build / 'ErraIntelVst3Host'
    inspect_executable(host, 'Standalone')
    for product, test in (('ErraSynth', 'note'), ('ErraSynthFX', 'reverb')):
        print('Intel stage VST3', test, flush=True)
        profile = work / ('audio-' + test)
        env = mac.probe_environment(profile)
        env.update(HOME=str(profile), CFFIXED_USER_HOME=str(profile), ERRA_SYNTH_SPLASH='0')
        (profile / 'offline.json').write_text('{"version":"0.4.25"}', encoding='utf8')
        proc = sp.run([host, product, files[(product, 'VST3')]], cwd=profile, env=env,
                      capture_output=True, timeout=180)
        reason = {3: 'bundle', 4: 'class', 5: 'instance', 6: 'channels', 7: 'audio'}.get(proc.returncode, 'process')
        need(proc.returncode == 0, 'VST3 ' + test + ' failure at ' + reason)
        baseline, output = audio_result(proc.stdout.decode('utf8', 'replace'), test)
        print('PASS VST3', test, 'baseline RMS', baseline, 'output RMS', output, flush=True)


def audio_result(text, test):
    pattern = r'^PASS VST3 ' + test + r' baseline=([0-9.e+-]{1,20}) output=([0-9.e+-]{1,20})$'
    values = re.findall(pattern, text, re.M)
    need(len(values) == 1, 'Missing or repeated VST3 audio evidence')
    baseline, output = map(float, values[0])
    need(math.isfinite(baseline) and math.isfinite(output) and baseline >= 0
         and output > max(1e-5, 10 * baseline), 'Silent, non-finite or unchanged VST3 audio')
    return baseline, output


def run(kit, lock):
    known = {Path(n).name for n in json.loads((kit / 'manifest.json').read_bytes())['source']}
    flags = ['--build-only', '--jobs', '2', '--fx', '--all-formats', '--probes']
    print('Running', *flags, flush=True)
    with sp.Popen(['bash', 'build-macos.sh', *flags], cwd=kit, stdout=sp.PIPE, stderr=sp.STDOUT) as process:
        for line in process.stdout:
            stage = line.decode('utf8', 'replace').strip()
            if stage in ('--- ' + k + ' ---' for k in STAGES):
                print('Intel stage', stage[4:-4], flush=True)
    runs = list((kit / 'runs').glob('mac-*'))
    need(len(runs) == 1, 'Expected one native run')
    work = runs[0]
    if process.returncode:
        failure(work, known)
    summary = json.loads((work / 'report/summary.json').read_bytes())
    stage = summary.get('failed_stage')
    if process.returncode or summary.get('result') != 'passed':
        raise SystemExit('Intel failure at ' + (stage if stage in STAGES else 'bootstrap'))
    validate_report(work, summary, lock)
    sys.path.insert(0, str(kit / 'opensynth/scripts'))
    import mac_build as mac
    render(work, kit, mac, bundles(work, mac), known)
    print('PASS six binaries and two offline VST3 renders. AU metadata only. No device or DAW test.')
