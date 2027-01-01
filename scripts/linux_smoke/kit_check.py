"""Validate the locked public ModuleKit without npm, HOME, user files or installation."""
from pathlib import Path
import hashlib, sys
from zipfile import ZipFile
root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tools'))
from pack_module_kit import files, pack
from test_module_kit import Links, check_examples

def check(dest):
    if not __debug__:
        raise SystemExit('Assertions are required')
    expected = {}
    for src, dst in files():
        f = root / src
        assert f.is_file() and f.resolve() == f and root in f.parents
        assert not Path(dst).is_absolute() and '..' not in Path(dst).parts and dst not in expected
        expected[dst] = f.read_bytes()
    assert len(expected) == 42
    pack(dest, offline_cache=None)
    disk = {f.relative_to(dest).as_posix():f.read_bytes() for f in dest.rglob('*') if f.is_file()}
    assert disk == expected
    Links(dest).feed((dest / 'START_HERE.html').read_text(encoding='utf8'))
    check_examples(dest / 'faust')
    archive = dest.with_name(dest.name + '.zip')
    pack(archive, archive=True, offline_cache=None)
    with ZipFile(archive) as z:
        assert z.testzip() is None and len(z.namelist()) == len(expected)
        assert {n:z.read(n) for n in z.namelist()} == {'ModuleKit/'+k:v for k,v in expected.items()}
    sha = hashlib.sha256()
    for name, data in sorted(expected.items()):
        sha.update((name + ' ' + hashlib.sha256(data).hexdigest() + '\n').encode())
    print('PASS ModuleKit folder + zip', len(expected), sha.hexdigest())

if __name__ == '__main__':
    check(Path(sys.argv[1]).resolve())
