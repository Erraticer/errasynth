"""Windows/Inno acceptance test for the two installers, using a packed no-VST2 release.
The instrument uses LiteInstrument (no external Sessions inputs).

By default python tools/test_installer_windows.py RELEASE_DIRECTORY only compiles
and audits the disposable wizards. Add --run only inside a throwaway Windows VM
to exercise installs and uninstalls. Only randomized, isolated HKCU keys are used.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time
import uuid

ROOT = Path(__file__).resolve().parents[1]


def write(file, text):
    file.write_text(text, encoding='utf-8-sig')


def audit_ready_advice(text, fx, sessions=False):
    """Check the ISPP output for each actual package, without running Setup."""
    for lang in ('english', 'chinesesimplified'):
        prompt = re.findall(rf'(?m)^{lang}\.PrivilegesRequiredOverrideText1=(.+)$', text)
        if len(prompt) != 1 or prompt[0].count('%1') != 1:
            raise ValueError(f'Missing install mode prompt or product placeholder for {lang}')

    for key, expected in (('ScopeAll', True), ('ScopeCurrent', True), ('SkinAccount', True),
                          ('SkillAccount', not fx), ('SessionsAccount', sessions)):
        if (f"CustomMessage('{key}')" in text) != expected:
            raise ValueError(f'Unexpected ready-page reference for {key}')
        for lang in ('english', 'chinesesimplified'):
            if bool(re.search(rf'(?m)^{lang}\.{key}=\S', text)) != expected:
                raise ValueError(f'Unexpected translation for {lang}.{key}')
    task = re.findall(r'(?im)^\s*Name:\s*"agentskill";[^\n]*$', text)
    if fx:
        if task or 'OfferAgentSkill(' in text:
            raise ValueError('FX must not register the instrument skill')
    else:
        if len(task) != 1 or re.search(r'(?i)\b(?:unchecked|checkedonce|components)\b', task[0]):
            raise ValueError('Offer the skill by default for every instrument format')
        offer = text.partition('procedure OfferAgentSkill(')[2].partition('end;')[0]
        page = text.partition('procedure CurPageChanged(')[2].partition('end;')[0]
        if ('OfferAgentSkill(CurPageID);' not in page
                or 'if (CurPageID <> wpSelectTasks) or SkillDefaultShown or WizardSilent then Exit;' not in offer
                or 'SkillDefaultShown := True;' not in offer
                or "if not ExplicitSetupTasks then WizardSelectTasks('agentskill');" not in offer
                or not all(f"Pos('/{key}=', Arg)" in text for key in ('TASKS', 'MERGETASKS', 'LOADINF'))):
            raise ValueError('Offer the skill once without overriding unattended or explicit choices')
        if re.search(r'(?im)^UsePreviousTasks\s*=\s*(no|false)\b', text):
            raise ValueError('Preserve unrelated upgrade choices')
    body = text.split('function PersonalTaskAdvice:', 1)[-1].split('end;', 1)[0]
    if 'if not IsAdminInstallMode then Exit;' not in body:
        raise ValueError('Personal task advice must be scoped to all-users mode')
    for task, key in [('sessions', 'SessionsAccount'), ('agentskill', 'SkillAccount')]:
        if f"CustomMessage('{key}')" in text and not re.search(
                rf"if WizardIsTaskSelected\('{task}'\) then\s+Result := Result \+ CustomMessage\('{key}'\)", body):
            raise ValueError(f'Advice missing its task guard for {task}')


def audit(expanded, uid, peer, app, fx, prior=False):
    """Inspect the actual ISPP output before allowing a test executable to run."""
    text = expanded.read_text('utf-8-sig')
    active = '\n'.join(line.strip() for line in text.splitlines()
                       if not line.lstrip().startswith((';', '//')))
    sections = set(re.findall(r'(?m)^\[(\w+)\]', active))
    allowed = {'Setup', 'Languages', 'Messages', 'CustomMessages', 'Types', 'Components',
               'Tasks', 'Files', 'Registry', 'Code'}
    if sections - allowed or r'software\errasynth' in active.lower() or re.search(
            r'(?i)\b(?:ShellExec|Exec)(?:AsOriginalUser)?\s*\(|\bReg(?:Write|Delete)\w*'
            r'|\{(?:userdocs|commoncf64|commonpf64|localappdata|autodesktop)\}', active):
        raise ValueError('Unexpected external action or location')
    for directive, value in [('AppId', uid), ('DefaultDirName', str(app)),
                             ('PrivilegesRequired', 'lowest'), ('CloseApplications', 'no')]:
        if re.findall('(?im)^' + directive + '=(.*)$', active) != [value]:
            raise ValueError('Unsafe ' + directive)
    if 'PrivilegesRequiredOverridesAllowed=' in active:
        raise ValueError('Unexpected elevation override')
    roots = re.findall(r'(?im)^Root:.*$', active)
    if prior:
        if roots or 'Files' in sections or 'Registry' in sections:
            raise ValueError('Prior fixture must have no payload')
        return
    if 'PeerId := ' + repr(peer) + ';' not in active or re.search(
            r'(?i)\{[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}\}', active):
        raise ValueError('Unexpected product identity')
    if (f"Result := '{app}\\TestVST3';" not in active or active.count(f"Other := '{app}\\Other'") != 2
            or 'Unexpected QA target' not in active or 'UninstallFilesDir={app}\\Uninstall-Standalone-VST3' not in active):
        raise ValueError('Unexpected path probe or uninstall directory')
    audit_ready_advice(active, fx)
    sources = re.findall(r'(?im)^Source:.*$', active)
    if not sources or any(r'\Sessions' in line for line in sources):
        raise ValueError('Expected no-library test payload')
    for line in sources:
        target = re.search(r'DestDir: "([^"]+)"', line)
        if not target or not re.fullmatch(r'\{app\}(?:\\[^\\:{}.][^\\:{}]*)*', target[1]):
            raise ValueError('Unexpected destination: ' + line)
    if fx:
        if roots or 'AgentBridge' in active:
            raise ValueError('FX must not ship Bridge')
    else:
        key = QA_BRIDGE + uid
        copies = [line for line in sources if 'AgentBridge' in line]
        if (len(copies) != 1 or not copies[0].endswith(
                r'\AgentBridge\*"; DestDir: "{app}\AgentBridge"; Flags: ignoreversion recursesubdirs createallsubdirs')
                or not re.search(r'(?m)^Name: "bridge"; .*Types: full custom; Flags: fixed$', active)):
            raise ValueError('Expected unconditional Bridge copy')
        if (len(roots) != 1 or not roots[0].startswith('Root: HKA; Subkey: "' + key + '";')
                or 'Components:' in roots[0] or f"RegQueryStringValue(HKA, '{key}', 'AgentBridge', Registered)" not in active
                or 'BridgeError := CheckBridge(True);' not in active
                or 'Result := CheckBridge(False);' not in active
                or 'if BridgeVerified then Result := 0 else Result := 25;' not in active
                or 'QA Bridge verified' not in active):
            raise ValueError('Missing isolated Bridge registration or mandatory validation')


QA_UNINSTALL = 'Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\'
QA_BRIDGE = 'Software\\'


def probe(compiler, package, work, fx, execute):
    name = 'ErraSynth FX' if fx else 'ErraSynth'
    label = name.replace(' ', '')
    script = work / 'installer' / (label + '.iss')
    src = (ROOT / 'installer' / script.name).read_text('utf-8-sig')
    app = work / label
    uid = 'ErraSetupQA-' + uuid.uuid4().hex
    peer = 'ErraSetupQA-' + uuid.uuid4().hex
    key = QA_UNINSTALL + uid + '_is1'
    # Inno owns and refreshes its uninstall key. Use a sibling test product
    # key for Bridge like the real product does, keyed by the random test ID.
    bridge_key = QA_BRIDGE + uid
    src = src.replace(r'Software\ErraSynth', bridge_key)
    src = re.sub(r'(?m)^AppId=.*$', 'AppId=' + uid, src)
    src = re.sub(r'(?ms)^\[(Icons|UninstallRun|Run)\]\n.*?(?=^\[)', '', src)
    src = re.sub(r'(?m)^DefaultDirName=.*$', lambda _: 'DefaultDirName=' + str(app), src)
    src = src.replace('PrivilegesRequired=admin', 'PrivilegesRequired=lowest')
    src = src.replace('PrivilegesRequiredOverridesAllowed=commandline dialog', '')
    src = src.replace('CloseApplications=yes', 'CloseApplications=no')
    # No process enumeration, external commands, registration of Skill or Sessions.
    src = re.sub(r'(?ms)^function (?:ScanTasklist|WhoHolds|LoadedByHost)\b.*?^end;\n', '', src)
    src = src.replace('HostLoaded := LoadedByHost();', "HostLoaded := '';")
    src = src.replace('Who := WhoHolds(Held);', "Who := '';")
    if not fx:
        start = src.index('  if not BridgeVerified then Exit;', src.index('procedure CurStepChanged'))
        end = src.index('\nend;', start)
        src = src[:start] + "  if (CurStep = ssPostInstall) and BridgeVerified then Log('QA Bridge verified');" + src[end:]
    src = src.replace('SolidCompression=yes', 'SolidCompression=no').replace('Compression=lzma2/max', 'Compression=zip/1')
    for function, target in [('Vst3Dir', 'TestVST3'), ('Vst2BaseDir', 'TestVST2')]:
        src = src.replace('DestDir: "{code:' + function + '}', 'DestDir: "{app}\\' + target)
    src = src.replace('DestDir: "{userdocs}', 'DestDir: "{app}\\TestDocuments')
    expanded = work / (label + '-expanded.iss')
    src += '\n#expr SaveToFile("' + str(expanded) + '")\n'
    src = src.replace("  Log('Installation paths:", "  Log('QA tasks ' + WizardSelectedTasks(False));\n  Log('Installation paths:")
    write(script, src)
    shared = work / 'installer' / 'PluginWizard.iss'
    code = (ROOT / 'installer' / shared.name).read_text('utf-8-sig')
    code = re.sub(r"(?m)^  PeerId := '.*';$", "  PeerId := '" + peer + "';", code)
    code = re.sub(r'(?ms)^function ProgramsBase\b.*?(?=^#ifdef NoVst2)',
                  lambda _: "function Vst3Dir(Param: String): String;\nbegin\n"
                            f"  Result := '{app}\\TestVST3';\nend;\n\n", code)
    code = re.sub(r'(?ms)^procedure OpenVst3Folder\b.*?^end;',
                  'procedure OpenVst3Folder(Sender: TObject);\nbegin\nend;', code)
    code = re.sub(r"(?m)^    Other := ExpandConstant\(.*?\)(;?)$",
                  lambda m: f"    Other := '{app}\\Other'" + m[1], code)
    code = code.replace('  Dir := RemoveBackslashUnlessRoot(ExpandFileName(AppDir));',
                        "  if CompareText(AppDir, '" + str(app) + "') <> 0 then begin "
                        "Result := 'Unexpected QA target'; Exit; end;\n"
                        "  Dir := RemoveBackslashUnlessRoot(ExpandFileName(AppDir));")
    code = code.replace("  LegacyBase := GetPreviousData('{#Vst2Key}', '');",
                        "  LegacyBase := GetPreviousData('{#Vst2Key}', '');\n  Log('QA previous [' + LegacyBase + ']');")
    code = code.replace('or WizardSilent or WizardForm.YesRadio.Visible', 'or False')
    code = code.replace('  Memo.Text := Text;', """  Memo.Text := Text;
  Log('QA finish ' + IntToStr(Memo.Height) + ' ' + IntToStr(Memo.Width));""")
    if code.count(f"Other := '{app}\\Other'") != 2 or 'Unexpected QA target' not in code:
        raise ValueError('Unsafe test probe')
    write(shared, code)
    exe = work / (label + '.exe')
    flags = ['/DNoVst2', '/DAppVersion=0.4.31'] + ([] if fx else ['/DLiteInstrument'])
    build = subprocess.run([compiler, *flags, '/DReleaseDir=' + str(package), '/O' + str(work),
                            '/F' + label, script], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if build.returncode:
        raise RuntimeError(build.stdout[-1500:].decode('utf-8', errors='replace'))
    audit(expanded, uid, peer, app, fx)
    common = ['/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/NOCLOSEAPPLICATIONS']
    base = str(work / ('My VST2 ' + label))
    marker = app / 'Other' / (name + '.vst3') / 'Contents/x86_64-win' / (name + '.vst3')

    def run(tag, *args, lang='english', failure=None):
        log = work / (label + '-' + tag + '.log')
        ret = subprocess.run([exe, *common, '/DIR=' + str(app), '/LOG=' + str(log),
                              '/LANG=' + lang, *args], timeout=100)
        text = log.read_text('utf-8-sig', errors='replace')
        if (ret.returncode == 0) != (failure is None):
            print(name, tag, 'unexpected result', ret.returncode, flush=True)
            for line in text.splitlines():
                if 'QA ' in line or 'Agent Bridge' in line:
                    print(line.replace(str(work), '<fixture>')[:240], flush=True)
            raise AssertionError((name, tag, ret.returncode))
        if failure:
            assert failure in text, (tag, text[-700:])
        elif fx:
            assert not (app / 'AgentBridge').exists()
        else:
            import winreg
            assert 'QA Bridge verified' in text
            access = winreg.KEY_READ | winreg.KEY_WOW64_64KEY
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, bridge_key, 0, access) as handle:
                assert Path(winreg.QueryValueEx(handle, 'AgentBridge')[0]) == app / 'AgentBridge'
            for item in (package / 'AgentBridge').rglob('*'):
                if item.is_file():
                    assert (app / item.relative_to(package)).read_bytes() == item.read_bytes(), item
        print(name, tag, ret.returncode, flush=True)
        return text

    def uninstall():
        for folder in (app / 'Uninstall-Standalone-VST3', app):
            uninstaller = folder / 'unins000.exe'
            if uninstaller.is_file():
                if uninstaller.resolve() != uninstaller:
                    raise ValueError('Redirected test uninstaller')
                subprocess.run([uninstaller, *common], timeout=90, check=True)
                until = time.monotonic() + 12
                while uninstaller.exists() and time.monotonic() < until:
                    time.sleep(.1)
                assert not uninstaller.exists(), 'Disposable uninstaller did not exit cleanly'

    dll = app / 'TestVST2' / name / (name + '.dll')
    binary = app / 'TestVST3' / marker.relative_to(app / 'Other')
    standalone = app / (name + '.exe')
    bridge = app / 'AgentBridge/ErraSynthBridge.exe'

    def uninstall_current():
        import winreg
        assert (app / 'Uninstall-Standalone-VST3/unins000.exe').is_file()
        access = winreg.KEY_READ | winreg.KEY_WOW64_64KEY
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, key, 0, access) as uninstall_key:
            assert winreg.QueryValueEx(uninstall_key, 'DisplayVersion')[0] == '0.4.31'
        uninstall()
        for item in (key, bridge_key):
            try:
                with winreg.OpenKey(winreg.HKEY_CURRENT_USER, item, 0, access):
                    raise AssertionError('Disposable registration remains')
            except FileNotFoundError:
                pass
        print(name, 'disposable registration removed', flush=True)

    def current():
        run('invalid', '/COMPONENTS=' + ('' if fx else 'bridge'), failure='Select the standalone app or VST3.')
        run('empty', '/COMPONENTS=vst2', failure='Select the standalone app or VST3.')
        assert not any(p.exists() for p in (dll, binary, standalone, bridge))
        a = run('default', lang='chinesesimplified')
        size = re.search(r'QA finish (\d+) (\d+)', a)
        assert size and min(map(int, size.groups())) > 60
        assert '另一目录已有同名' in a and 'FL Studio' in a
        assert ('QA tasks desktopicon' if fx else 'QA tasks agentskill,desktopicon') in a
        for target, original in [(binary, marker),
                                 (standalone, package/'Standalone'/standalone.name)]:
            assert target.read_bytes() == original.read_bytes()
            assert len(list((target.parent/'ModuleKit/faust/offline').glob('*.tgz'))) == 2
        assert bridge.exists() == (not fx)
        assert not dll.exists() and not (app / 'Sessions').exists()
        a = run('optout', '/COMPONENTS=vst3', '/TASKS=')
        assert 'Another VST3 copy exists' in a
        assert re.search(r'QA tasks *$', a, re.MULTILINE)
        assert 'Standalone app    Skipped' in a
        assert not dll.exists() and standalone.exists()
        a = run('upgrade')
        # Keep an explicit opt-out when a silent upgrade inherits its task list.
        assert re.search(r'QA tasks *$', a, re.MULTILINE)
        assert 'Standalone app    Skipped' in a and 'Another VST3 copy exists' in a
        a = run('standalone', '/COMPONENTS=standalone', '/TASKS=desktopicon')
        assert 'VST3    Skipped' in a and 'QA tasks desktopicon' in a
        uninstall_current()
        assert marker.exists() and not any(p.exists() for p in (dll, binary, standalone, bridge))
        run('vst3-only', '/COMPONENTS=vst3')
        assert binary.exists() and not dll.exists() and not standalone.exists()
        if not fx:
            bridge.write_bytes(b'old version')
            run('replace', '/COMPONENTS=vst3,!bridge', '/TASKS=')
        uninstall_current()
        run('standalone-only', '/COMPONENTS=standalone', '/TASKS=')
        assert standalone.exists() and not binary.exists() and not dll.exists()

    # Compile both upgrade seeds before any wizard is allowed to run.
    def seed(components, normal=False):
        tag = label + ('-normal' if normal else '-optional' if components else '-prior')
        legacy = work / (tag + '.iss')
        listing = ''
        if components:
            listing = """UninstallFilesDir={app}\\Uninstall-Standalone-VST3
[Types]
Name: "full"; Description: "full"
Name: "custom"; Description: "custom"; Flags: iscustom
[Components]
Name: "standalone"; Description: "standalone"; Types: full
Name: "vst3"; Description: "VST3"; Types: full
Name: "bridge"; Description: "optional"; Types: full
"""
        previous_key = 'FxVst2Dir' if fx else 'Vst2Dir'
        previous = work / (tag + '-expanded.iss')
        write(legacy, f"""[Setup]
AppId={uid}
AppName={uid}
AppVersion={'0.4.30' if normal else '0.4.28' if components else '0.4.18'}
DefaultDirName={app}
PrivilegesRequired=lowest
ArchitecturesInstallIn64BitMode=x64compatible
CloseApplications=no
{listing}[Tasks]
Name: "desktopicon"; Description: "desktop"
Name: "agentskill"; Description: "skill"{'' if normal else '; Flags: unchecked'}
[Code]
procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  SetPreviousData(PreviousDataKey, '{previous_key}', ExpandConstant('{{param:PRIOR|}}'));
end;
#expr SaveToFile("{previous}")
""")
        subprocess.run([compiler, '/O' + str(work), '/F' + tag, legacy],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=True)
        audit(previous, uid, peer, app, fx, prior=True)
        return work / (tag + '.exe')

    prior = seed(False)
    optional = None if fx else seed(True)
    normal = None if fx else seed(True, normal=True)
    print(name, 'compiled and audited', uid, 'including', 1 if fx else 3, 'upgrade seeds', flush=True)
    if not execute:
        return
    marker.parent.mkdir(parents=True)
    shutil.copyfile(package / 'VST3' / marker.relative_to(app / 'Other'), marker)
    try:
        current()
    finally:
        uninstall()
    if normal:
        # A .30-like task that defaults on, deliberately deselected on this test AppId.
        try:
            subprocess.run([normal, *common, '/COMPONENTS=vst3', '/TASKS='], check=True, timeout=60)
            a = run('normal-optout')
            assert 'Standalone app    Skipped' in a and re.search(r'QA tasks *$', a, re.MULTILINE)
            assert binary.exists() and bridge.exists() and not standalone.exists()
            a = run('normal-reenable', '/MERGETASKS=agentskill')
            assert re.search(r'QA tasks agentskill *$', a, re.MULTILINE)
            a = run('normal-disable', '/MERGETASKS=!agentskill')
            assert re.search(r'QA tasks *$', a, re.MULTILINE)
            print('PASS default-on task, inherited opt-out and explicit merge', flush=True)
        finally:
            uninstall()
    if optional:
        try:
            subprocess.run([optional, *common, '/COMPONENTS=vst3', '/TASKS='], check=True, timeout=60)
            assert not bridge.exists()
            a = run('previous-bridge-unselected')
            assert 'Standalone app    Skipped' in a and binary.exists() and not standalone.exists()
        finally:
            uninstall()

    for tag, path, old_plugin in [
        ('prior-blank', '', Path(base) / name / dll.name),
        ('prior-custom', base, Path(base) / name / dll.name),
        ('prior-parent', str(work), work / dll.name),
        ('prior-child', str(app / 'Old'), app / 'Old' / name / dll.name),
    ]:
        old_plugin.parent.mkdir(parents=True, exist_ok=True)
        old_plugin.write_bytes(b'legacy fixture')
        try:
            subprocess.run([prior, *common, '/PRIOR=' + path], check=True, timeout=60)
            a = run(tag)
            assert 'QA tasks desktopicon' in a and 'QA tasks agentskill' not in a
            assert not dll.exists() and binary.exists() and standalone.exists()
            for log in (a, run(tag + '-again')):
                assert 'QA previous [' + path + ']' in log
        finally:
            uninstall()
        assert old_plugin.read_bytes() == b'legacy fixture'
        assert not any(p.exists() for p in (dll, binary, standalone, bridge))

    # A genuine legacy DLL conflicts only in the selected runtime directory.
    for fmt, directory, target in [('standalone', app, standalone), ('vst3', binary.parent, binary)]:
        directory.mkdir(parents=True, exist_ok=True)
        old = directory / dll.name
        old.write_bytes(b'shared fixture')
        try:
            run('shared-' + fmt, '/COMPONENTS=' + fmt, failure='This component would replace files shared')
            assert old.read_bytes() == b'shared fixture'
            assert not target.exists() and not bridge.exists()
            if fmt == 'standalone':
                run('shared-vst3-safe', '/COMPONENTS=vst3')
                assert binary.exists() and not standalone.exists()
        finally:
            uninstall()
        assert old.read_bytes() == b'shared fixture'
        old.unlink()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('package', type=Path)
    p.add_argument('--iscc', default=shutil.which('ISCC') or r'C:\Program Files (x86)\Inno Setup 6\ISCC.exe')
    mode = p.add_mutually_exclusive_group()
    mode.add_argument('--compile-only', action='store_true', help='Compile and audit only (default)')
    mode.add_argument('--run', action='store_true', help='Execute only in a disposable Windows VM')
    args = p.parse_args()
    if os.name != 'nt' or not __debug__:
        raise SystemExit('Run on Windows with Python assertions enabled')
    with tempfile.TemporaryDirectory(prefix='ErraSetup-') as folder:
        work = Path(folder).resolve()
        if not work.is_relative_to(Path(tempfile.gettempdir()).resolve()):
            raise ValueError('Unexpected test workspace')
        if any(char in str(work) for char in "'{};"):
            raise ValueError('Use a plain temporary path for the generated Inno scripts')
        shutil.copytree(ROOT / 'installer', work / 'installer')
        (work / 'resources/branding').mkdir(parents=True)
        shutil.copy2(ROOT / 'resources/branding/ErraSynth.ico', work / 'resources/branding')
        for fx in [False, True]:
            probe(args.iscc, args.package.resolve(), work, fx, args.run)


if __name__ == '__main__':
    main()
