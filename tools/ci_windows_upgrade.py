"""Hosted-only Inno smoke checks for real product AppIds and both install scopes.

Uses only public 0.4.30 payloads. Never run the setup program on a developer PC.
"""
import ctypes
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import winreg

from ci_windows_install import PRODUCTS, ROOT, SETUPS, digest, require_vm

UNINSTALL = 'Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\'
COMMON = ['/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/NOCLOSEAPPLICATIONS']
BASE = COMMON + ['/LANG=english', '/TASKS=', '/MERGETASKS=!agentskill,!sessions,!desktopicon']
USER = winreg.HKEY_CURRENT_USER
MACHINE = winreg.HKEY_LOCAL_MACHINE


def value(hive, subkey, field):
    try:
        with winreg.OpenKey(hive, subkey, 0, winreg.KEY_READ | winreg.KEY_WOW64_64KEY) as h:
            return winreg.QueryValueEx(h, field)[0] if field else True
    except FileNotFoundError:
        return None


def registration(scope, name, field=''):
    return value(scope, UNINSTALL + PRODUCTS[name] + '_is1', field)


def bridge(scope):
    return value(scope, r'Software\ErraSynth', 'AgentBridge')


def inventory(folder):
    return {p.relative_to(folder).as_posix(): digest(p) for p in folder.rglob('*') if p.is_file()}


def short_form(folder):
    """Use a real filesystem alias, never a guessed tilde path."""
    out = ctypes.create_unicode_buffer(32768)
    result = ctypes.windll.kernel32.GetShortPathNameW(str(folder), out, len(out))
    assert 0 < result < len(out)
    candidate = Path(out.value)
    assert candidate.samefile(folder)
    return candidate


def upgrade_root(work):
    """Prefer the regular job directory. Some runner volumes disable short names."""
    require_vm()
    if short_form(work) != work:
        return work
    local = Path(os.environ['LOCALAPPDATA']).resolve()
    temp = local / 'Temp'
    if temp.is_dir() and temp.resolve() == temp and temp.drive != work.drive:
        alternate = Path(tempfile.mkdtemp(prefix='ErraQA-names-', dir=temp))
        assert alternate.parent == temp and alternate.resolve() == alternate
        if short_form(alternate) != alternate:
            return alternate
    return work


def name_variants(path):
    short = short_form(path)
    choices = [('case', path.with_name(path.name.swapcase()))]
    if short != path:
        choices.append(('short', short))
        mixed = path.with_name(short.name)
        if mixed not in (short, path):
            choices.append(('mixed', mixed))
    else:
        print('Diagnostic filesystem did not expose an 8.3 name', flush=True)
    for label, alias in choices:
        assert str(alias) != str(path) and alias.samefile(path)
        yield label, alias


def stock_skins():
    """Check only the three public themes, in this disposable account."""
    require_vm()
    folder = ctypes.create_unicode_buffer(260)
    assert ctypes.windll.shell32.SHGetFolderPathW(None, 5, None, 0, folder) == 0
    expected = ROOT / 'installer/Skins'
    target = Path(folder.value) / 'ErraSynth/Skins'
    names = ['Graphite.erratheme', 'Mist.erratheme', 'Porcelain.erratheme']
    assert all(digest(target / n) == digest(expected / n) for n in names)


def diagnostic(label, result, log):
    print('Diagnostic', label, 'exit', result, 'has_log', log.exists(), flush=True)
    if not log.is_file():
        return
    rows = log.read_text(encoding='utf-8-sig', errors='replace').splitlines()
    selected = [line for line in rows if any(k in line.lower() for k in
                ('exception', 'runtime error', 'failed', 'this folder', 'cannot', 'unexpected',
                 'access violation', 'preparetoinstall', 'already', 'another product', 'occupied'))]
    for line in (selected[-12:] + rows[-10:]):
        if not any(k in line.lower() for k in ('command line:', 'parameters:', 'https://')):
            print('Detail', line.replace(str(log.parent), '<work>')[:250], flush=True)


def install(exe, work, label, flags, error=''):
    logfile = work / (label + '.log')
    assert not logfile.exists()
    run = subprocess.run([exe, *BASE, '/LOG=' + str(logfile), *flags], timeout=140)
    contents = logfile.read_text(encoding='utf-8-sig', errors='replace')
    if (run.returncode != 0) != bool(error) or error not in contents:
        diagnostic(label, run.returncode, logfile)
        # No environment, registry, or full install logs in the public output.
        print('Setup result', label, run.returncode, flush=True)
        for line in contents.splitlines():
            if any(k in line for k in ('Error ', 'failed', 'not allowed', 'already', 'This folder',
                                       'must be', 'conflict', 'Unable', 'Another', 'cannot', 'select')):
                print(line[:240], flush=True)
        raise AssertionError(label)
    assert 'Sessions import completed' not in contents
    if not error:
        print('PASS', label, 'installed', flush=True)


def check_registration(scope, name, path, version):
    for field in ('Inno Setup: App Path', 'InstallLocation'):
        s = registration(scope, name, field)
        assert s and Path(s.strip().strip('"')) == path, (name, field)
    assert registration(scope, name, 'DisplayVersion') == version
    chosen = registration(scope, name, 'Inno Setup: Selected Components')
    assert chosen and 'vst3' in chosen.lower().split(',') and 'standalone' not in chosen.lower(), name


def coexistence(work, stage, compiled, scope, flag, common):
    """Exercise real file-sharing errors and preserve the sibling in either uninstall order."""
    require_vm()
    assert work.parent == Path(os.environ['RUNNER_TEMP']).resolve()
    mode = flag[1:].lower()
    names = list(PRODUCTS) if scope == USER else list(reversed(PRODUCTS))
    roots = {n: work / ('Studio ' + mode + ' 乐器') / n for n in names}
    plugs = {n: common / 'VST3' / (n + '.vst3') for n in names}
    all_paths = list(roots.values()) + list(plugs.values())
    assert not any(p.exists() for p in all_paths)
    assert not any(registration(h, n) for n in names for h in (USER, MACHINE))
    assert not bridge(USER) and not bridge(MACHINE)
    for name in names:
        path = roots[name]
        plug = plugs[name]
        label = 'paired-' + mode + '-' + name.replace(' ', '')
        args = [flag, '/DIR=' + str(path), '/COMPONENTS=standalone,vst3']
        install(compiled[name], work, label + '-both', args)
        assert Path(registration(scope, name, 'InstallLocation')) == path
        assert registration(scope, name, 'DisplayVersion') == '0.4.31'
        standalone = path / (name + '.exe')
        assert digest(standalone) == digest(stage / 'Standalone' / standalone.name)
        assert inventory(plug) == inventory(stage / 'VST3' / plug.name)
        assert (path / 'AgentBridge').exists() == (name == 'ErraSynth')
        if name == 'ErraSynth':
            assert Path(bridge(scope)) == path / 'AgentBridge'
            assert inventory(path / 'AgentBridge') == inventory(stage / 'AgentBridge')
        held = [('standalone', standalone), ('vst3', plug / 'Contents/x86_64-win' / plug.name)]
        if name == 'ErraSynth':
            held.extend([('bridge', path / 'AgentBridge/ErraSynthBridge.exe'),
                         ('runtime', path / 'AgentBridge/_internal/python314.dll')])
        for kind, target in held:
            assert target.is_file() and target.resolve() == target
            before = snapshot(all_paths)
            log = work / (label + '-' + kind + '.log')
            with target.open('rb') as handle:
                result = subprocess.run([compiled[name], *BASE, '/LOG=' + str(log), *args], timeout=120)
                assert not handle.closed
            lines = log.read_text(encoding='utf-8-sig', errors='replace')
            if result.returncode != 7:
                diagnostic(label + '-' + kind, result.returncode, log)
                print('Diagnostic preflight intact', before == snapshot(all_paths), flush=True)
                control = work / (label + '-control.log')
                ret = subprocess.run([compiled[name], *BASE, '/LOG=' + str(control), *args], timeout=120)
                diagnostic(label + '-no-hold', ret.returncode, control)
                raise AssertionError((label, kind, result.returncode, 'unlocked', ret.returncode))
            assert 'Installation process succeeded' not in lines
            assert 'PrepareToInstall' in lines or 'Agent Bridge' in lines, (label, kind)
            assert snapshot(all_paths) == before, (label, kind, 'partial write')
            print('PASS locked', label, kind, 'blocked with no partial write', flush=True)
        install(compiled[name], work, label + '-unlocked', args)
        assert inventory(plug) == inventory(stage / 'VST3' / plug.name)
        assert digest(standalone) == digest(stage / 'Standalone' / standalone.name)
        if name == 'ErraSynth':
            assert inventory(path / 'AgentBridge') == inventory(stage / 'AgentBridge')
    print('PASS both installed', mode, 'standalone and VST3', flush=True)
    for i, name in enumerate(names):
        peer = names[1 - i]
        before = (inventory(roots[peer]), inventory(plugs[peer]))
        if not i:
            assert before[0] and before[1] and registration(scope, peer)
        file = roots[name] / 'Uninstall-Standalone-VST3/unins000.exe'
        assert file.resolve() == file and file.is_file()
        assert Path(registration(scope, name, 'UninstallString').strip('"')) == file
        subprocess.run([file, *COMMON], timeout=120, check=True)
        end = time.monotonic() + 12
        while file.exists() and time.monotonic() < end:
            time.sleep(.1)
        assert not inventory(roots[name]) and not plugs[name].exists()
        assert not registration(scope, name)
        assert before == (inventory(roots[peer]), inventory(plugs[peer]))
        if not i:
            assert Path(registration(scope, peer, 'InstallLocation')) == roots[peer]
            if peer == 'ErraSynth':
                assert Path(bridge(scope)) == roots[peer] / 'AgentBridge'
            else:
                assert not bridge(scope)
            print('PASS sibling intact', mode, 'removed', name, 'kept', peer, flush=True)
    assert not bridge(scope)
    print('PASS paired uninstall', mode, flush=True)


def snapshot(locations):
    keys = {}
    for scope in (USER, MACHINE):
        keys[scope] = [bridge(scope)]
        for name in PRODUCTS:
            values = [registration(scope, name, f) for f in (
                '', 'InstallLocation', 'DisplayVersion', 'Inno Setup: App Path',
                'Inno Setup: Selected Components', 'UninstallString')]
            keys[scope].append(values)
    return keys, {p: (p.exists(), inventory(p)) for p in locations}


def exercise(work, stage, inputs, compiled):
    require_vm()
    cleanup_issues = []
    assert work.parent == Path(os.environ['RUNNER_TEMP']).resolve()
    assert work.name.startswith('ErraQA-') and not work.is_symlink()
    reference = inventory(stage / 'AgentBridge')
    assert len(reference) == 71
    original = dict(zip(PRODUCTS, SETUPS))
    inst, effect = PRODUCTS
    scenarios = [
        (USER, '/CURRENTUSER', Path(os.environ['LOCALAPPDATA']) / 'Programs/Common'),
        (MACHINE, '/ALLUSERS', Path(os.environ['CommonProgramFiles'])),
    ]
    all_bundles = [base / 'VST3' / (n + '.vst3') for _, _, base in scenarios for n in PRODUCTS]
    base = upgrade_root(work)
    all_roots = [base / ('Audio ' + flag[1:].lower()) / (n + ' QA')
                 for _, flag, _ in scenarios for n in PRODUCTS]
    assert not any(p.exists() for p in all_bundles + all_roots)
    for scope, flag, common in scenarios:
        coexistence(work, stage, compiled, scope, flag, common)
        stock_skins()
        print('PASS public themes remain after paired uninstall', flag, flush=True)
    for scope, flag, common in scenarios:
        mode = flag[1:].lower()
        assert not any(registration(h, name) for h in (USER, MACHINE) for name in PRODUCTS)
        assert not bridge(USER) and not bridge(MACHINE)
        roots = {n: base / ('Audio ' + mode) / (n + ' QA') for n in PRODUCTS}
        bundles = {n: common / 'VST3' / (n + '.vst3') for n in PRODUCTS}
        assert all(not p.exists() for p in [*roots.values(), *bundles.values()])
        for name in PRODUCTS:
            path = roots[name]
            plug = bundles[name]
            label = mode + '-' + name.replace(' ', '')
            assert not path.exists() and not plug.exists()
            extra = [flag, '/DIR=' + str(path), '/COMPONENTS=vst3']
            install(inputs[original[name]], work, label + '-old', extra)
            check_registration(scope, name, path, '0.4.30')
            assert not (path / 'Sessions').exists() and not (path / (name + '.exe')).exists()
            assert inventory(plug) == inventory(stage / 'VST3' / plug.name)
            if name == inst:
                assert Path(bridge(scope)) == path / 'AgentBridge'
                assert inventory(path / 'AgentBridge') == reference
                print('PASS public .30 VST3-only includes Bridge', mode, flush=True)
            else:
                assert not (path / 'AgentBridge').exists() and not bridge(scope)
            keep = path / 'Keep this local file.txt'
            keep.write_bytes(b'not installer-owned')
            # No standalone EXE exists, so only the registry can detect mixed roots.
            peer = effect if name == inst else inst
            before = snapshot(all_bundles + all_roots)
            install(compiled[peer], work, label + '-other-product', extra,
                    'This folder belongs to the other ErraSynth product')
            assert snapshot(all_bundles + all_roots) == before
            print('PASS', label, 'other product refused, both scopes unchanged', flush=True)
            other = '/ALLUSERS' if scope == USER else '/CURRENTUSER'
            install(compiled[name], work, label + '-other-scope', [other, *extra[1:]],
                    'This folder belongs to an installation for a different user scope')
            assert snapshot(all_bundles + all_roots) == before
            print('PASS', label, 'other scope refused, both scopes unchanged', flush=True)
            for kind, alias in name_variants(path):
                shared = ['/DIR=' + str(alias), '/COMPONENTS=vst3']
                install(compiled[peer], work, label + '-peer-' + kind, [flag, *shared],
                        'This folder belongs to the other ErraSynth product')
                assert snapshot(all_bundles + all_roots) == before
                install(compiled[name], work, label + '-scope-' + kind, [other, *shared],
                        'This folder belongs to an installation for a different user scope')
                assert snapshot(all_bundles + all_roots) == before
                print('PASS alias', kind, label, 'both conflicts refused, no partial write', flush=True)
            # A matching .30 payload could produce a false pass if VST3 were skipped.
            # Move only two known files from the verified bundle created in this VM.
            for file in (name + '.vst3', 'ErraPresetIndex.exe'):
                src = plug / 'Contents/x86_64-win' / file
                assert src.is_file() and src.resolve() == src
                assert digest(src) == digest(stage / 'VST3' / plug.name / 'Contents/x86_64-win' / file)
                target = work / (label + '-old-' + file)
                assert not target.exists()
                shutil.move(src, target)
                assert not src.exists() and target.is_file()
            assert inventory(plug) != inventory(stage / 'VST3' / plug.name)
            # No /DIR or /COMPONENTS for the first upgrade: use the previous path and format.
            install(compiled[name], work, label + '-upgrade', [flag])
            check_registration(scope, name, path, '0.4.31')
            assert not (path / 'Sessions').exists() and not (path / (name + '.exe')).exists()
            assert inventory(plug) == inventory(stage / 'VST3' / plug.name)
            print('PASS', label, 'VST3 and index restored with inherited path and format', flush=True)
            if name == inst:
                assert Path(bridge(scope)) == path / 'AgentBridge'
                assert inventory(path / 'AgentBridge') == reference
                # Damage only this VM's verified, freshly installed .30 test files.
                require_vm()
                for rel in ('ErraSynthBridge.exe', '_internal/python314.dll'):
                    src = path / 'AgentBridge' / rel
                    dst = work / (label + '-old-' + src.name)
                    assert src.resolve() == src and digest(src) == reference[rel] and not dst.exists()
                    shutil.move(src, dst)
                # Deliberately stale lookup. A reinstall must restore both the key and all files.
                stale = work / (label + '-missing') / 'AgentBridge'
                assert not stale.exists() and Path(bridge(scope)) == path / 'AgentBridge'
                with winreg.OpenKey(scope, r'Software\ErraSynth', 0,
                                    winreg.KEY_SET_VALUE | winreg.KEY_WOW64_64KEY) as key:
                    winreg.SetValueEx(key, 'AgentBridge', 0, winreg.REG_SZ, str(stale))
                assert Path(bridge(scope)) == stale and inventory(path / 'AgentBridge') != reference
            else:
                assert not (path / 'AgentBridge').exists() and not bridge(scope)
            install(compiled[name], work, label + '-repeat', extra)
            check_registration(scope, name, path, '0.4.31')
            assert inventory(plug) == inventory(stage / 'VST3' / plug.name)
            if name == inst:
                assert inventory(path / 'AgentBridge') == reference
                assert Path(bridge(scope)) == path / 'AgentBridge'
                print('PASS', label, 'repaired 71 Bridge files and registration', flush=True)
            uninstaller = path / 'Uninstall-Standalone-VST3/unins000.exe'
            assert Path(registration(scope, name, 'UninstallString').strip('"')) == uninstaller
            assert uninstaller.is_file() and uninstaller.resolve() == uninstaller
            log = work / (label + '-uninstall.log')
            subprocess.run([uninstaller, *COMMON, '/LOG=' + str(log)], timeout=120, check=True)
            # Inno may still be removing the executable that initiated uninstall.
            remaining = lambda: sorted(p.relative_to(path).as_posix() for p in path.rglob('*')
                                       if p.is_file() and p != keep)
            early = remaining()
            if early:
                print('Uninstall immediate', label, len(early), early[:8], flush=True)
            deadline = time.monotonic() + 12
            while remaining() and time.monotonic() < deadline:
                time.sleep(.1)
            assert not registration(scope, name) and not bridge(scope)
            assert not plug.exists() and not (path / 'AgentBridge').exists()
            assert keep.read_bytes() == b'not installer-owned'
            late = remaining()
            if late:
                print('Uninstall residual', label, len(late), late[:12], flush=True)
                cleanup_issues.append((label, len(late), late[:8]))
            else:
                assert inventory(path) == {keep.name: digest(keep)}
                print('PASS', label, 'removed registered product, preserved user file', flush=True)
    assert not cleanup_issues, cleanup_issues
    assert not any(p.exists() for p in all_bundles)
    assert not any(registration(h, name) for h in (USER, MACHINE) for name in PRODUCTS)
    assert not bridge(USER) and not bridge(MACHINE)
    print('PASS both scopes and products, no VST3 or product registration left', flush=True)
    stock_skins()
    print('PASS all three public themes unchanged after four upgrades and removals', flush=True)
