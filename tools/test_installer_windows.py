"""Windows/Inno acceptance test for the two installers, using a packed release.

Run python tools/test_installer_windows.py RELEASE_DIRECTORY. Builds separate
test wizards with disposable AppIds. Only the per-test HKCU uninstall entry is
created for upgrade tests. No host, user skill, real plug-in or shortcut edits.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import uuid

ROOT = Path(__file__).resolve().parents[1]


def write(file, text):
    file.write_text(text, encoding='utf-8-sig')


def probe(compiler, package, work, fx):
    name = 'ErraSynth FX' if fx else 'ErraSynth'
    label = name.replace(' ', '')
    script = work / 'installer' / (label + '.iss')
    src = (ROOT / 'installer' / script.name).read_text('utf-8-sig')
    uid = '{{' + str(uuid.uuid4()).upper() + '}'
    # Keep native previous setup data inside the temporary installation ID.
    src = re.sub(r'(?m)^AppId=.*$', 'AppId=' + uid, src)
    src = re.sub(r'(?ms)^\[(Registry|Icons|UninstallRun|Run)\]\n.*?(?=^\[)', '', src)
    src = re.sub(r'(?m)^DefaultDirName=.*$', lambda _: 'DefaultDirName=' + str(work / label), src)
    src = src.replace('PrivilegesRequired=admin', 'PrivilegesRequired=lowest')
    src = src.replace('PrivilegesRequiredOverridesAllowed=commandline dialog', '')
    src = src.replace('CloseApplications=yes', 'CloseApplications=no')
    src = src.replace('HostLoaded := LoadedByHost();', "HostLoaded := '';")
    src = re.sub(r'(?s)procedure CurStepChanged.*?procedure CurUninstallStepChanged',
                 'procedure CurUninstallStepChanged', src)
    src = src.replace('SolidCompression=yes', 'SolidCompression=no').replace('Compression=lzma2/max', 'Compression=zip/1')
    for key, target in [('Vst3Dir', 'TestVST3'), ('Vst2BaseDir', 'TestVST2')]:
        src = src.replace('DestDir: "{code:' + key + '}', 'DestDir: "{app}\\' + target)
    src = src.replace('DestDir: "{userdocs}', 'DestDir: "{app}\\TestDocuments')
    if ('AppId=' + uid not in src or not all(d.startswith('{app}') for d in re.findall('DestDir: "([^"]+)', src))
        or any(x in src for x in ['[Icons]', '[Registry]', '[Run]', '[UninstallRun]', 'ExecAsOriginalUser'])):
        raise ValueError('Test isolation failure')
    src = src.replace("  Log('Installation paths:", "  Log('QA tasks ' + WizardSelectedTasks(False));\n  Log('Installation paths:")
    write(script, src)
    shared = work / 'installer' / 'PluginWizard.iss'
    code = (ROOT / 'installer' / shared.name).read_text('utf-8-sig')
    code = code.replace("Other := ExpandConstant('{commoncf64}\\VST3');", "Other := ExpandConstant('{app}\\Other');")
    code = code.replace("Folder := DefaultVst2Dir();", "Folder := ExpandConstant('{param:TESTDIR|}');")
    code = code.replace('  Vst2Page.Values[0] := Folder;', """  Vst2Page.Values[0] := Folder;
  Log('QA previous [' + Previous + ']');
  Log('QA suggested ' + Folder);""")
    code = code.replace('  Result := (PageID = Vst2Page.ID)', """  if PageID = Vst2Page.ID then
    Log('QA skip ' + IntToStr(Ord(not WantVst2)));
  Result := (PageID = Vst2Page.ID)""")
    code = code.replace('or WizardSilent or WizardForm.YesRadio.Visible', 'or False')
    code = code.replace('  Memo.Text := Text;', """  Memo.Text := Text;
  Log('QA finish ' + IntToStr(Memo.Height) + ' ' + IntToStr(Memo.Width));""")
    write(shared, code)
    app = work / label
    exe = work / (label + '.exe')
    with (work / (label + '.build')).open('wb') as out:
        subprocess.run([compiler, '/DReleaseDir=' + str(package), '/O' + str(work), '/F' + label, script],
                       stdout=out, stderr=subprocess.STDOUT, check=True)
    common = ['/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/NOCLOSEAPPLICATIONS']
    base = str(work / 'My VST2')
    marker = app / 'Other' / (name + '.vst3') / 'Contents/x86_64-win' / (name + '.vst3')
    marker.parent.mkdir(parents=True)
    shutil.copyfile(package / 'VST3' / marker.relative_to(app / 'Other'), marker)

    def run(tag, *args, lang='english', valid=True):
        log = work / (label + '-' + tag + '.log')
        ret = subprocess.run([exe, *common, '/DIR=' + str(app), '/LOG=' + str(log),
                              '/LANG=' + lang, *args], timeout=100)
        text = log.read_text('utf-8-sig', errors='replace')
        assert (ret.returncode == 0) == valid, (log, ret.returncode, text[-700:])
        print(name, tag, ret.returncode, flush=True)
        return text

    def uninstall():
        for uninstaller in app.glob('unins*.exe'):
            subprocess.run([uninstaller, *common], timeout=90, check=True)

    dll = app / 'TestVST2' / name / (name + '.dll')
    binary = app / 'TestVST3' / marker.relative_to(app / 'Other')
    standalone = app / (name + '.exe')
    bridge = app / 'AgentBridge/ErraSynthBridge.exe'
    try:
        run('invalid', '/COMPONENTS=' + ('' if fx else 'bridge'), valid=False)
        run('empty', '/COMPONENTS=vst2', valid=False)
        assert not any(p.exists() for p in (dll, binary, standalone, bridge))
        a = run('default', '/TESTDIR=' + base, lang='chinesesimplified')
        size = re.search(r'QA finish (\d+) (\d+)', a)
        assert size and min(map(int, size.groups())) > 60
        assert 'QA skip 0' in a and '另一目录已有同名' in a and 'FL Studio' in a
        assert ('QA tasks desktopicon' if fx else 'QA tasks agentskill,desktopicon') in a
        for target, original in [(dll, package/'VST'/dll.name), (binary, marker),
                                 (standalone, package/'Standalone'/standalone.name)]:
            assert target.read_bytes() == original.read_bytes()
            assert len(list((target.parent/'ModuleKit/faust/offline').glob('*.tgz'))) == 2
        assert bridge.exists() == (not fx)
        a = run('optout', '/COMPONENTS=vst3', '/TASKS=')
        assert 'QA skip 1' in a and 'Another VST3 copy exists' in a
        assert re.search(r'QA tasks *$', a, re.MULTILINE)
        assert 'VST2    Skipped' in a and 'Standalone app    Skipped' in a
        assert dll.exists() and standalone.exists()
        a = run('upgrade')
        assert 'QA suggested ' + base in a and 'QA skip 1' in a and 'VST2    Skipped' in a
        a = run('restore', '/COMPONENTS=vst2')
        assert 'QA skip 0' in a and 'VST3    Skipped' in a and 'Another VST3 copy' not in a
        assert 'QA suggested ' + base in a
        a = run('standalone', '/COMPONENTS=standalone', '/TASKS=desktopicon')
        assert 'QA skip 1' in a and 'VST3    Skipped' in a and 'QA tasks desktopicon' in a
        uninstall()
        assert marker.exists() and not any(p.exists() for p in (dll, binary, standalone, bridge))
        run('vst3-only', '/COMPONENTS=vst3')
        assert binary.exists() and not any(p.exists() for p in (dll, standalone, bridge))
    finally:
        uninstall()

    # Pre-components versions only saved the VST2 folder and additional tasks.
    legacy = work / (label + '-prior.iss')
    key = 'FxVst2Dir' if fx else 'Vst2Dir'
    write(legacy, f"""[Setup]
AppId={uid}
AppName={uid}
AppVersion=0.4.18
DefaultDirName={app}
PrivilegesRequired=lowest
ArchitecturesInstallIn64BitMode=x64compatible
CloseApplications=no
[Tasks]
Name: "desktopicon"; Description: "desktop"
Name: "agentskill"; Description: "skill"; Flags: unchecked
[Code]
procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  SetPreviousData(PreviousDataKey, '{key}', ExpandConstant('{{param:PRIOR|}}'));
end;
""")
    with (work / (label + '.prior-build')).open('wb') as out:
        subprocess.run([compiler, '/O' + str(work), '/Fprior', legacy],
                       stdout=out, stderr=subprocess.STDOUT, check=True)
    for tag, path in [('prior-blank', ''), ('prior-custom', base)]:
        try:
            subprocess.run([work / 'prior.exe', *common, '/PRIOR=' + path], check=True, timeout=60)
            a = run(tag, '/TESTDIR=' + str(work/'fallback'))
            assert 'QA tasks desktopicon' in a and 'agentskill' not in a
            assert dll.is_file() == bool(path)
            assert binary.exists() and standalone.exists()
            if path:
                assert 'QA suggested ' + path in a
        finally:
            uninstall()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('package', type=Path)
    p.add_argument('--iscc', default=shutil.which('ISCC') or r'C:\Program Files (x86)\Inno Setup 6\ISCC.exe')
    args = p.parse_args()
    if os.name != 'nt' or not __debug__:
        raise SystemExit('Run on Windows with Python assertions enabled')
    with tempfile.TemporaryDirectory(prefix='ErraSetup-') as folder:
        work = Path(folder)
        shutil.copytree(ROOT / 'installer', work / 'installer')
        (work / 'resources/branding').mkdir(parents=True)
        shutil.copy2(ROOT / 'resources/branding/ErraSynth.ico', work / 'resources/branding')
        for fx in [False, True]:
            probe(args.iscc, args.package.resolve(), work, fx)


if __name__ == '__main__':
    main()
