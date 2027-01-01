"""Run with ERRA_MODULE_KIT_DIR and ERRA_WINDOWS_LICENCES for material tests."""
from contextlib import redirect_stderr
import io
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import pack_module_kit as packer
import windows_delivery as delivery


class Packaging(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def test_default_local_only(self):
        output = io.StringIO()
        with redirect_stderr(output):
            self.assertEqual(delivery.check_inputs({}), {})
        self.assertIn('ERRA_SOURCE_URL', output.getvalue())
        self.assertIn('LOCAL ONLY', output.getvalue())
        packer.pack(self.root / 'legacy')
        self.assertTrue((self.root / 'legacy/faust/package.json').is_file())

    def test_strict_requires_explicit_inputs(self):
        for value in ('1', 'true', ''):
            with self.assertRaises(ValueError):
                delivery.check_inputs({'ERRA_PUBLIC_WINDOWS': value})

    def test_reject_corrupt_archive(self):
        path = self.root / 'extra.zip'
        path.write_bytes(b'not the pinned file')
        with self.assertRaises(ValueError):
            delivery.supplement(path)

    @unittest.skipUnless(os.getenv('ERRA_MODULE_KIT_DIR'), 'offline kit required')
    def test_three_kits_checked_independently(self):
        source = Path(os.environ['ERRA_MODULE_KIT_DIR'])
        env = {'ERRA_MODULE_KIT_DIR': str(source)}
        (self.root / 'VERSION.txt').write_text('products: synth + fx')
        kits = [self.root / 'Standalone/ModuleKit']
        for name in ('ErraSynth', 'ErraSynth FX'):
            kits.append(self.root / 'VST3' / (name + '.vst3') / 'Contents/x86_64-win/ModuleKit')
        for path in kits:
            packer.pack(path, kit_dir=source)
        delivery.stage_check(self.root, {}, env)
        for path in kits:
            bad = path / 'faust/offline/old.tgz'
            bad.write_bytes(b'legacy')
            with self.assertRaises(ValueError):
                delivery.stage_check(self.root, {}, env)
            bad.unlink()
        kits[-1].rename(kits[-1].with_name('Other'))
        with self.assertRaises(ValueError):
            delivery.stage_check(self.root, {}, env)

    def test_bridge_notice_rejects_unknown_input(self):
        for files in ({}, {'Windows-BRIDGE.md': b'changed'}):
            with patch.object(delivery, 'supplement', return_value=files):
                with self.assertRaisesRegex(ValueError, 'Unexpected Windows Bridge notice'):
                    delivery.distribution_supplement('fixture')
        path = self.root / 'wrong.zip'
        path.write_bytes(b'not the pinned archive')
        with self.assertRaisesRegex(ValueError, 'Unexpected Windows licence ZIP'):
            delivery.distribution_supplement(path)

    @unittest.skipUnless(os.getenv('ERRA_WINDOWS_LICENCES'), 'Windows supplement required')
    def test_bridge_notice_only(self):
        path = os.environ['ERRA_WINDOWS_LICENCES']
        raw = delivery.supplement(path)
        with redirect_stderr(io.StringIO()):
            actual = delivery.check_inputs({'ERRA_WINDOWS_LICENCES': path})
        name = 'Windows-BRIDGE.md'
        self.assertEqual(set(raw), set(actual))
        self.assertEqual([k for k in raw if raw[k] != actual[k]], [name])
        self.assertIn(b'VST3-only installations', actual[name])
        self.assertIn(b'personal Skill is optional', actual[name])
        self.assertIn(b'FX installer and FX ZIP do not include', actual[name])
        tail = b' The frozen console'
        self.assertIn(tail, raw[name])
        self.assertTrue(actual[name].endswith(raw[name][raw[name].index(tail):]))

    def test_source_receipt(self):
        env = {'ERRA_PUBLIC_WINDOWS': '1', 'ERRA_SOURCE_URL': delivery.REPO,
               'ERRA_COMPILER_SOURCE_URL': delivery.REPO + '/releases/download/test/' + delivery.COMPILER}
        commit = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=delivery.ROOT, text=True).strip()
        source = self.root / 'SOURCE.md'
        rows = ['    git clone ' + delivery.REPO, '    git checkout ' + commit,
                'Compiler source: ' + env['ERRA_COMPILER_SOURCE_URL']]
        source.write_text('\n'.join(rows))
        delivery.stage_check(self.root, {}, env)
        for row in rows:
            source.write_text('\n'.join(s for s in rows if s != row))
            with self.assertRaises(ValueError):
                delivery.stage_check(self.root, {}, env)

    @unittest.skipUnless(os.getenv('ERRA_MODULE_KIT_DIR'), 'offline kit required')
    def test_real_kit(self):
        original = Path(os.environ['ERRA_MODULE_KIT_DIR'])
        src = self.root / 'input'
        out = self.root / 'output'
        shutil.copytree(original, src)
        packer.pack(out, kit_dir=src)
        self.assertEqual(delivery.kit_files(original, source_input=True), delivery.kit_files(out))
        with self.assertRaises(FileExistsError):
            packer.pack(out, kit_dir=src)
        other = self.root / 'second'
        with self.assertRaises(ValueError):
            packer.pack(other, kit_dir=src, offline_cache=self.root)
        old = src / 'faust/offline/old.tgz'
        old.write_bytes(b'old')
        with self.assertRaises(ValueError):
            packer.pack(other, kit_dir=src)
        old.unlink()
        lock = src / 'faust/package-lock.json'
        lock.write_bytes(b'{}')
        with self.assertRaises(ValueError):
            packer.pack(other, kit_dir=src)
        lock.unlink()
        with self.assertRaises(ValueError):
            packer.pack(other, kit_dir=src)
        self.assertFalse(other.exists())

    @unittest.skipUnless(os.getenv('ERRA_WINDOWS_LICENCES') and os.getenv('ERRA_MODULE_KIT_DIR')
                         and os.getenv('ERRA_PORTABLE_SOURCE'),
                         'both external inputs required')
    def test_materials_and_source(self):
        env = {k: os.environ[k] for k in ('ERRA_WINDOWS_LICENCES', 'ERRA_MODULE_KIT_DIR', 'ERRA_PORTABLE_SOURCE')}
        env['ERRA_PUBLIC_WINDOWS'] = '1'
        with self.assertRaisesRegex(ValueError, 'ERRA_SOURCE_URL'):
            delivery.check_inputs(env)
        env['ERRA_SOURCE_URL'] = delivery.REPO
        with self.assertRaisesRegex(ValueError, 'ERRA_COMPILER_SOURCE_URL'):
            delivery.check_inputs(env)
        env['ERRA_COMPILER_SOURCE_URL'] = delivery.REPO + '/releases/download/test/' + delivery.COMPILER
        with patch.object(delivery.subprocess, 'check_output', return_value=b''):
            self.assertEqual(len(delivery.check_inputs(env)), 55)
        with patch.object(delivery.subprocess, 'check_output', return_value=b'M changed'):
            with self.assertRaisesRegex(ValueError, 'clean source'):
                delivery.check_inputs(env)
        env['ERRA_COMPILER_SOURCE_URL'] = 'file:///private'
        with self.assertRaises(ValueError):
            delivery.check_inputs(env)


if __name__ == '__main__':
    unittest.main()
