"""Test the Windows installer scripts in a fresh GitHub-hosted VM.

All product files come from public v0.4.30. No new build is uploaded.
Local use with --cache and --work prepares inputs and compiles only.
"""
import argparse
import ctypes
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from urllib.request import urlopen
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
RELEASE = 'https://github.com/Erraticer/errasynth/releases/download/v0.4.30/'
ARCHIVES = {
    'ErraSynth_FX_Windows_x64_v0.4.30_f6e6496.zip': (
        32799841, '4b4e70bd4eab3e0bd1dcdc20f59ffb61839903bd8411b0977aa224e17957e664'),
    'ErraSynth_Windows_x64_v0.4.30_f6e6496.zip': (
        227468434, 'a8c66d7fa694930247e6dc02e26f9d4824614c6ddb8c5c33269c9a716538ee47'),
}
SETUPS = {
    'ErraSynth_Setup_v0.4.30_f6e6496.exe': (
        92646792, '8fd51495cdeb7347d12925ac254b5e6a51c978a696071e3af4ad0944ba10f7e2'),
    'ErraSynth_FX_Setup_v0.4.30_f6e6496.exe': (
        25718607, '5a9c56e6f3ab39f1d49e5eed14dff24f302c6dc4a0a42d388a7dfc3509328f10'),
}
PRODUCTS = {
    'ErraSynth': '{8E3A2C41-5B7D-4F2A-9C63-1D4E7B20A5F8}',
    'ErraSynth FX': '{47773CD7-A2BC-48B0-8C13-DAC1EFE2D10E}',
}
STAGE = '9061144c2e892bba33f7951d029e6b5cac7ff4a36f7f505d8b0f6869b117f192'
BRANCH = 'refs/heads/ci/windows-0431-install'


def digest(file):
    with file.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def collect(work, cache):
    result = {}
    for name, (size, sha) in {**ARCHIVES, **SETUPS}.items():
        file = (cache or work) / name
        if not cache:
            with urlopen(RELEASE + name, timeout=100) as incoming, file.open('xb') as stream:
                assert incoming.status == 200 and incoming.url.startswith('https://')
                shutil.copyfileobj(incoming, stream)
        if file.stat().st_size != size or digest(file) != sha:
            raise ValueError('Public input mismatch: ' + name)
        result[name] = file
        print('Verified v0.4.30', name, flush=True)
    return result


def prepare(work, sources):
    # Never extract Sessions. Use the instrument version note for the combined stage.
    stage = work / 'payload'
    stage.mkdir()
    receipts = {}
    for name in ARCHIVES:
        root = 'ErraSynth-FX-0.4.30/' if '_FX_' in name else 'ErraSynth-0.4.30/'
        with ZipFile(sources[name]) as archive:
            for item in archive.infolist():
                assert item.filename.startswith(root)
                rel = item.filename[len(root):]
                if rel not in ('SOURCE.md', 'VERSION.txt') and not rel.startswith(
                        ('Standalone/', 'VST3/', 'licences/', 'tools/')):
                    continue
                if rel.startswith(('Standalone/AgentBridge/', 'Standalone/tools/')):
                    rel = rel[len('Standalone/'):]
                path = stage / rel
                assert path.resolve().is_relative_to(stage) and path.relative_to(stage).as_posix() == rel
                block = archive.read(item)
                sha = hashlib.sha256(block).hexdigest()
                if rel in receipts and rel != 'VERSION.txt':
                    assert receipts[rel] == sha
                    continue
                receipts[rel] = sha
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(block)
    table = ''.join(f'{receipts[k]}  {k}\n' for k in sorted(receipts))
    assert len(receipts) == 439 and hashlib.sha256(table.encode()).hexdigest() == STAGE
    assert sum(k.startswith('AgentBridge/') for k in receipts) == 71
    assert not (stage / 'Sessions').exists()
    print('PASS public fixture, 439 files, 71 Bridge files, no Sessions', flush=True)
    return stage


def compile_products(compiler, stage, work):
    compiled = {}
    for name in PRODUCTS:
        label = name.replace(' ', '')
        lite = ['/DLiteInstrument'] if name == 'ErraSynth' else []
        source = ROOT / 'installer' / (label + '.iss')
        # Only the setup metadata is advanced. PE payloads remain at v0.4.30.
        cmd = [compiler, '/Qp', '/DNoVst2', *lite, '/DAppVersion=0.4.31',
               '/DReleaseDir=' + str(stage), '/O' + str(work), '/F' + label, source]
        p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
        if p.returncode:
            print(p.stdout[-1800:].decode(errors='replace'), flush=True)
            raise RuntimeError('Product script failed to compile: ' + name)
        compiled[name] = work / (label + '.exe')
        assert compiled[name].stat().st_size > 1000000
        print('PASS unmodified setup script', name, flush=True)
    return compiled


def require_vm():
    expected = dict(GITHUB_ACTIONS='true', GITHUB_EVENT_NAME='push',
                    GITHUB_REPOSITORY='Erraticer/errasynth', GITHUB_REF=BRANCH,
                    RUNNER_ENVIRONMENT='github-hosted', RUNNER_OS='Windows', RUNNER_ARCH='X64')
    if any(os.environ.get(k) != value for k, value in expected.items()):
        raise RuntimeError('Requires the dedicated public Windows CI branch and hosted runner')
    if not ctypes.windll.shell32.IsUserAnAdmin():
        raise RuntimeError('Expected a disposable hosted administrator account')
    check = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
    assert check == os.environ['GITHUB_SHA']


def main():
    if os.name != 'nt' or not __debug__ or sys.version_info < (3, 11):
        raise SystemExit('Requires Windows and Python 3.11+ with assertions on')
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--cache', type=Path)
    p.add_argument('--work', type=Path)
    p.add_argument('--hosted', action='store_true')
    args = p.parse_args()
    if args.hosted:
        if args.cache or args.work:
            p.error('Hosted runs always use fresh inputs')
        require_vm()
        work = Path(tempfile.mkdtemp(prefix='ErraQA-', dir=os.environ['RUNNER_TEMP'])).resolve()
    else:
        if not (args.cache and args.work):
            p.error('Local checks require --cache FOLDER and --work NEW_FOLDER')
        work = args.work.resolve()
        work.mkdir()
    iscc = Path(os.environ['ProgramFiles(x86)']) / 'Inno Setup 6' / 'ISCC.exe'
    if not iscc.is_file():
        raise FileNotFoundError('ISCC not found on this image')
    inputs = collect(work, args.cache)
    stage = prepare(work, inputs)
    compiled = compile_products(iscc, stage, work)
    if args.hosted:
        require_vm()
        # Operate only on the signed-off public payload and a temporary home.
        subprocess.run([sys.executable, '-B', ROOT / 'tools/agent_skill_test.py',
                        stage / 'AgentBridge/ErraSynthBridge.exe'], check=True, timeout=160)
    disposable = subprocess.run([sys.executable, '-B', ROOT / 'tools/test_installer_windows.py', stage,
                                 '--iscc', iscc, '--run' if args.hosted else '--compile-only'],
                                timeout=900)
    if not args.hosted:
        disposable.check_returncode()
        print('PASS local compile-only checks, no installer was executed')
        return
    print('Disposable matrix exit code', disposable.returncode, flush=True)
    require_vm()
    from ci_windows_upgrade import exercise
    exercise(work, stage, inputs, compiled)
    disposable.check_returncode()
    print('PASS disposable installer matrix and real product upgrade paths', flush=True)


if __name__ == '__main__':
    main()
