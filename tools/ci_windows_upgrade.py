"""Hosted-only Inno smoke checks for real product AppIds and both install scopes.

Uses only public 0.4.28 payloads. Never run the setup program on a developer PC.
"""
import os
from pathlib import Path
import shutil
import subprocess
import time
import winreg

from ci_windows_install import PRODUCTS, SETUPS, digest, require_vm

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


def install(exe, work, label, flags, error=''):
    logfile = work / (label + '.log')
    assert not logfile.exists()
    run = subprocess.run([exe, *BASE, '/LOG=' + str(logfile), *flags], timeout=140)
    contents = logfile.read_text(encoding='utf-8-sig', errors='replace')
    if (run.returncode != 0) != bool(error) or error not in contents:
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
    all_roots = [work / ('Audio ' + flag[1:].lower()) / (n + ' QA')
                 for _, flag, _ in scenarios for n in PRODUCTS]
    assert not any(p.exists() for p in all_bundles + all_roots)
    for scope, flag, common in scenarios:
        mode = flag[1:].lower()
        assert not any(registration(h, name) for h in (USER, MACHINE) for name in PRODUCTS)
        assert not bridge(USER) and not bridge(MACHINE)
        roots = {n: work / ('Audio ' + mode) / (n + ' QA') for n in PRODUCTS}
        bundles = {n: common / 'VST3' / (n + '.vst3') for n in PRODUCTS}
        assert all(not p.exists() for p in [*roots.values(), *bundles.values()])
        for name in PRODUCTS:
            path = roots[name]
            plug = bundles[name]
            label = mode + '-' + name.replace(' ', '')
            assert not path.exists() and not plug.exists()
            extra = [flag, '/DIR=' + str(path), '/COMPONENTS=vst3']
            install(inputs[original[name]], work, label + '-old', extra)
            check_registration(scope, name, path, '0.4.28')
            assert not (path / 'Sessions').exists() and not (path / (name + '.exe')).exists()
            assert not (path / 'AgentBridge').exists()
            assert inventory(plug) == inventory(stage / 'VST3' / plug.name)
            if name == inst:
                assert not bridge(scope)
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
            # An unchanged .28 payload could produce a false pass if VST3 were skipped.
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
            check_registration(scope, name, path, '0.4.29')
            assert not (path / (name + '.exe')).exists()
            assert inventory(plug) == inventory(stage / 'VST3' / plug.name)
            print('PASS', label, 'VST3 and index restored with inherited path and format', flush=True)
            if name == inst:
                assert Path(bridge(scope)) == path / 'AgentBridge'
                assert inventory(path / 'AgentBridge') == reference
                (path / 'AgentBridge/ErraSynthBridge.exe').write_bytes(b'old test file')
                (path / 'AgentBridge/_internal/python314.dll').unlink()
            else:
                assert not (path / 'AgentBridge').exists() and not bridge(scope)
            install(compiled[name], work, label + '-repeat', extra)
            check_registration(scope, name, path, '0.4.29')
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
