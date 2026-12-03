#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Payload-free patcher guards and independent assembly identity checks."""
import hashlib
import importlib.util
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('owner_patch', HERE/'patch_aproc_read_v1.py')
patch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patch)


class PatcherGuards(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.payload = self.root/'payload.bin'
        self.output = self.root/'owner.bin'
        self.payload.write_bytes(b'unsupported')

    def tearDown(self):
        self.temp.cleanup()

    def invoke(self, optimize=False):
        args = [sys.executable] + (['-O'] if optimize else [])
        run = subprocess.run(args+[str(HERE/'patch_aproc_read_v1.py'),
            '--payload', str(self.payload), '--output', str(self.output)],
            capture_output=True, text=True, timeout=15)
        self.assertNotEqual(run.returncode, 0)
        self.assertNotIn('output_sha256', run.stdout)
        return run.stderr

    def test_wrong_size(self):
        self.assertIn('578048-byte', self.invoke())
        self.assertFalse(self.output.exists())

    def test_wrong_hash(self):
        self.payload.write_bytes(bytes(patch.INPUT_BYTES))
        self.assertIn('SHA-256', self.invoke())
        self.assertFalse(self.output.exists())

    def test_optimized_python_still_checks_hash(self):
        self.payload.write_bytes(bytes(patch.INPUT_BYTES))
        self.assertIn('SHA-256', self.invoke(optimize=True))
        self.assertFalse(self.output.exists())

    def test_missing_input(self):
        self.payload.unlink()
        self.assertIn('regular', self.invoke())
        self.assertFalse(self.output.exists())

    def test_directory_input(self):
        self.payload.unlink()
        self.payload.mkdir()
        self.assertIn('regular', self.invoke())
        self.assertFalse(self.output.exists())

    def test_existing_output_preserved(self):
        self.output.write_bytes(b'prior artifact\n')
        stamp = self.output.stat().st_mtime_ns
        self.assertIn('already exists', self.invoke())
        self.assertEqual(self.output.read_bytes(), b'prior artifact\n')
        self.assertEqual(self.output.stat().st_mtime_ns, stamp)

    def test_dangling_output_symlink_preserved(self):
        target = self.root/'absent.bin'
        self.output.symlink_to(target)
        self.assertIn('already exists', self.invoke())
        self.assertTrue(self.output.is_symlink())
        self.assertFalse(target.exists())

    def test_input_not_overwritten(self):
        self.output = self.payload
        self.assertIn('already exists', self.invoke())
        self.assertEqual(self.payload.read_bytes(), b'unsupported')

    def test_rejected_buffer_not_changed(self):
        source = bytearray(patch.INPUT_BYTES)
        before = hashlib.sha256(source).digest()
        with self.assertRaisesRegex(ValueError, 'SHA-256'):
            patch.patch_payload(source)
        self.assertEqual(hashlib.sha256(source).digest(), before)


class AssemblyIdentity(unittest.TestCase):
    def test_helper_branches_resolve_to_pinned_entry(self):
        self.assertEqual(len(patch.PATCH), 64)
        for site, opcode in [(0xd720, 0xeb), (0xd730, 0xeb), (0xd748, 0xea)]:
            word = struct.unpack_from('<I', patch.PATCH, site-patch.PATCH_OFFSET)[0]
            self.assertEqual(word >> 24, opcode)
            displacement = word & 0xffffff
            if displacement & 0x800000:
                displacement -= 0x1000000
            self.assertEqual(site+8+4*displacement, 0x270)

    def test_source_assembles_to_exact_patch_without_relocations(self):
        compiler = os.environ.get('APROC_CLANG') or shutil.which('clang')
        if not compiler:
            self.skipTest('Clang with the ARM target is required for assembly identity')
        with tempfile.TemporaryDirectory() as temp:
            output = Path(temp)/'owner.o'
            subprocess.run([compiler, '--target=armv6-none-eabi', '-c',
                str(HERE/'aproc_read_v1.S'), '-o', str(output)], check=True,
                capture_output=True, timeout=30)
            data = output.read_bytes()
        self.assertEqual(data[:6], b'\x7fELF\x01\x01')
        self.assertEqual(struct.unpack_from('<HH', data, 16), (1, 40))
        offset = struct.unpack_from('<I', data, 32)[0]
        stride, count, names_index = struct.unpack_from('<HHH', data, 46)
        self.assertEqual(stride, 40)
        sections = [struct.unpack_from('<10I', data, offset+i*stride) for i in range(count)]
        names = sections[names_index]
        strings = data[names[4]:names[4]+names[5]]
        code = []
        for section in sections:
            self.assertFalse(section[1] in (4, 9) and section[5], 'Unresolved ELF relocations')
            name = strings[section[0]:].split(b'\0', 1)[0]
            if name == b'.text.owner_aproc_read_v1':
                code.append(data[section[4]:section[4]+section[5]])
        self.assertEqual(code, [patch.PATCH])


if __name__ == '__main__':
    unittest.main(verbosity=2)
