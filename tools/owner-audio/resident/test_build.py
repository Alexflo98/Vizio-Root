#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the built owner's ELF packaging and fail-closed structural checks.

Requires a resident ELF produced by build.py; no vendor payload or hardware.
"""
import argparse
import importlib.util
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
SPEC = importlib.util.spec_from_file_location('resident_build', Path(__file__).with_name('build.py'))
BUILD = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(BUILD)
DATA = None
ELF = None


class Tests(unittest.TestCase):
    def setUp(self):
        self.data = bytearray(DATA)
        h = struct.unpack_from('<16sHHIIIIIHHHHHH', self.data)
        self.phoff, self.shoff, self.phnum, self.shnum = h[5], h[6], h[10], h[12]
        _, sections, symbols, _ = BUILD.inspect_elf(bytes(self.data))
        self.sections = {item['name']: item for item in sections}
        self.symbols = {item['name']: item for item in symbols}

    def put(self, offset, value):
        struct.pack_into('<I', self.data, offset, value)

    def refused(self):
        with self.assertRaises(ValueError):
            BUILD.inspect_elf(bytes(self.data))

    def symbol_position(self, name):
        symtab = self.sections['.symtab']
        strings = self.sections['.strtab']
        table = self.data[strings['file_offset']:strings['file_offset']+strings['bytes']]
        for p in range(symtab['file_offset'], symtab['file_offset']+symtab['bytes'], 16):
            nm = struct.unpack_from('<I', self.data, p)[0]
            if bytes(table[nm:]).split(b'\0', 1)[0].decode('ascii') == name:
                return p
        raise AssertionError('Missing symbol '+name)

    def section_position(self, name):
        address = self.sections[name]['address']
        for index in range(self.shnum):
            p = self.shoff+index*40
            s = struct.unpack_from('<10I', self.data, p)
            if s[3] == address and s[4] == self.sections[name]['file_offset']:
                return p
        raise AssertionError('Missing section '+name)

    def test_valid_staging_and_immutable_inputs(self):
        before = bytes(self.data)
        binary, _, _, segments = BUILD.inspect_elf(before)
        self.assertEqual(len(binary), 131072)
        self.assertEqual(binary[0x10000:], bytes(65536))
        self.assertEqual(segments[0]['address'], 0x01800000)
        self.assertEqual(bytes(self.data), before)
        self.assertEqual(BUILD.inspect_elf(before)[0], binary)

    def test_wrong_elf_class(self):
        self.data[4] = 2
        self.refused()

    def test_wrong_endianness(self):
        self.data[5] = 2
        self.refused()

    def test_wrong_machine(self):
        struct.pack_into('<H', self.data, 18, 62)
        self.refused()

    def test_wrong_entry(self):
        self.put(24, 0x01800004)
        self.refused()

    def test_segment_writable_executable(self):
        self.put(self.phoff+24, 7)
        self.refused()

    def test_segment_physical_alias(self):
        self.put(self.phoff+12, 0x03800000)
        self.refused()

    def test_segment_outside_reservation(self):
        self.put(self.phoff+20, 0x20004)
        self.refused()

    def test_overlapping_segments(self):
        self.put(self.phoff+32+8, 0x01800000)
        self.put(self.phoff+32+12, 0x01800000)
        self.refused()

    def test_initialized_context_data(self):
        self.put(self.phoff+32+16, 1)
        self.refused()

    def test_relocation_section(self):
        self.put(self.section_position('.rodata')+4, 9)
        self.refused()

    def test_allocated_section_outside_region(self):
        self.put(self.section_position('.rodata')+12, 0x01820000)
        self.refused()

    def test_undefined_symbol(self):
        struct.pack_into('<H', self.data, self.symbol_position('__aeabi_memclr8')+14, 0)
        self.refused()

    def test_report_abi_size(self):
        self.put(self.symbol_position('owner_terminal_report')+8, 672)
        self.refused()

    def test_wrong_factory_helper(self):
        self.put(self.symbol_position('owner_factory_mailbox_write')+4, 0x274)
        self.refused()

    def test_wrong_context_address(self):
        self.put(self.symbol_position('owner_terminal_context')+4, 0x01810100)
        self.refused()

    def test_truncated_header(self):
        with self.assertRaises(ValueError):
            BUILD.inspect_elf(bytes(self.data[:40]))

    def test_two_data_segments(self):
        self.put(self.phoff+24, 6)
        self.refused()

    def test_two_code_segments(self):
        self.put(self.phoff+32+24, 5)
        self.refused()

    def test_code_segment_shifted_away_from_entry(self):
        self.put(self.phoff+8, 0x01800004)
        self.put(self.phoff+12, 0x01800004)
        self.refused()

    def test_data_segment_not_covering_stack(self):
        self.put(self.phoff+32+20, 0x1000)
        self.refused()

    def test_mutable_section_marked_executable(self):
        self.put(self.section_position('.owner_context')+8, 7)
        self.refused()

    def test_mutable_section_made_file_backed(self):
        self.put(self.section_position('.owner_context')+4, 1)
        self.refused()

    def test_rodata_section_file_offset_outside_load(self):
        p = self.section_position('.rodata')
        self.put(p+16, self.sections['.rodata']['file_offset']-4)
        self.refused()

    def test_rodata_section_in_mutable_region(self):
        self.put(self.section_position('.rodata')+12, 0x01811000)
        self.refused()

    def test_dangling_output_symlink_does_not_create_target(self):
        with tempfile.TemporaryDirectory(dir=ELF.parent) as name:
            folder = Path(name)
            target, link = folder/'absent-target', folder/'output-link'
            link.symlink_to(target)
            run = subprocess.run([sys.executable, '-B', str(Path(__file__).with_name('build.py')),
                                  '--output', str(link)], capture_output=True, text=True, timeout=10)
            self.assertNotEqual(run.returncode, 0)
            self.assertIn('symlink', run.stderr)
            self.assertFalse(target.exists())
            self.assertTrue(link.is_symlink())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--elf', type=Path, required=True)
    args = parser.parse_args()
    ELF = args.elf.resolve()
    DATA = ELF.read_bytes()
    unittest.main(argv=[sys.argv[0]], verbosity=2)
