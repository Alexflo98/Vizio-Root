#!/usr/bin/env python3
"""Offline synthetic-ELF/newc tests. Run: python3 tools/owner-modules/test_pack_mute_diag.py."""
import importlib.util
import os
from pathlib import Path
import stat
import struct
import subprocess
import sys
import tempfile
import unittest

MODULES = Path(__file__).resolve().parent
SPEC = importlib.util.spec_from_file_location("packer", MODULES / "pack_mute_diag.py")
PACKER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PACKER)


def header(kind, entry=0, phoff=0, shoff=0, phnum=0, shnum=0, shstrndx=0):
    ident = b"\x7fELF\x01\x01\x01" + b"\0" * 9
    return bytearray(ident + struct.pack("<HHIIIIIHHHHHH", kind, 40, 1, entry,
        phoff, shoff, 0x05000000, 52, 32 if phnum else 0, phnum,
        40 if shnum else 0, shnum, shstrndx))


def init_image():
    data = header(2, entry=0x10054, phoff=52, phnum=1)
    data += struct.pack("<IIIIIIII", 1, 0, 0x10000, 0x10000, 88, 88, 5, 4096)
    data += b"\x00\x00\xa0\xe1"  # Placeholder ARM instruction; never executed.
    return data


def module_image():
    data = header(1, shoff=52, shnum=3, shstrndx=1)
    names = b"\0.shstrtab\0.text\0"
    data += b"\0" * 40
    data += struct.pack("<IIIIIIIIII", 1, 3, 0, 0, 172, len(names), 0, 0, 1, 0)
    data += struct.pack("<IIIIIIIIII", 11, 1, 6, 0, 192, 4, 0, 0, 4, 0)
    data += names + b"\0" * (-len(names) % 4) + b"\x00\x00\xa0\xe1"
    return data


def entries(data):
    offset = 0
    result = []
    while True:
        assert data[offset:offset + 6] == b"070701"
        fields = [int(data[offset + 6 + i * 8:offset + 14 + i * 8], 16) for i in range(13)]
        name_end = offset + 110 + fields[11]
        name = data[offset + 110:name_end]
        assert name.endswith(b"\0")
        name = name[:-1].decode()
        payload_start = (name_end + 3) & ~3
        payload_end = payload_start + fields[6]
        assert not any(data[name_end:payload_start])
        payload = data[payload_start:payload_end]
        offset = (payload_end + 3) & ~3
        assert not any(data[payload_end:offset])
        result.append((name, fields, payload))
        if name == "TRAILER!!!":
            assert not any(data[offset:]) and len(data) % 512 == 0
            return result


class Packaging(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.directory = Path(self.temp.name)
        self.init = init_image()
        self.module = module_image()
        self.write()

    def tearDown(self):
        self.temp.cleanup()

    def write(self):
        (self.directory / PACKER.INIT_NAME).write_bytes(self.init)
        (self.directory / PACKER.MODULE_NAME).write_bytes(self.module)

    def test_exact_contents_metadata_and_reproducibility(self):
        self.assertEqual((PACKER.INIT_NAME, PACKER.MODULE_NAME, PACKER.OUTPUT_NAME),
                         ("mute-diag-init", "owner_mute_diag.ko", "mute-diag-initramfs.cpio"))
        first = PACKER.pack(self.directory)
        rows = entries(first)
        self.assertEqual([r[0] for r in rows], ["dev", "sys", "dev/console", "init", "owner_mute_diag.ko", "TRAILER!!!"])
        self.assertEqual([r[1][0] for r in rows], list(range(1, 7)))
        self.assertEqual([r[1][1] for r in rows], [0o40755, 0o40755, 0o20600, 0o100755, 0o100644, 0])
        for _, fields, _ in rows:
            self.assertEqual([fields[n] for n in (2, 3, 5, 7, 8, 12)], [0] * 6)
            self.assertEqual(fields[4], 1)
        self.assertEqual(rows[2][1][9:11], [5, 1])
        self.assertEqual([r[0] for r in rows if stat.S_ISREG(r[1][1])], ["init", "owner_mute_diag.ko"])
        self.assertEqual(rows[3][2], self.init)
        self.assertEqual(rows[4][2], self.module)
        (self.directory / "unrelated-file").write_bytes(b"must not be included")
        os.chmod(self.directory / PACKER.INIT_NAME, 0o600)
        os.utime(self.directory / PACKER.MODULE_NAME, (123456789, 123456789))
        self.assertEqual(first, PACKER.pack(self.directory))

    def test_invalid_fixed_names_and_file_types(self):
        for name in ("../init", "/init", "mute-init", "owner_mute_status.ko", "owner_clock_diag.ko",
                     "dev/../init", "init\0evil"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                PACKER.entry(name)
        for name in (PACKER.INIT_NAME, PACKER.MODULE_NAME):
            with self.subTest(name=name):
                path = self.directory / name
                moved = self.directory / (name + ".other")
                path.rename(moved)
                with self.assertRaises(FileNotFoundError): PACKER.pack(self.directory)
                path.symlink_to(moved)
                with self.assertRaises(ValueError): PACKER.pack(self.directory)
                path.unlink(); path.mkdir()
                with self.assertRaises(ValueError): PACKER.pack(self.directory)
                path.rmdir(); os.mkfifo(path)
                with self.assertRaises(ValueError): PACKER.pack(self.directory)
                path.unlink(); moved.rename(path)

    def test_cli_fixed_output_and_failed_validation_preserves_output(self):
        command = [sys.executable, str(MODULES / "pack_mute_diag.py"), str(self.directory)]
        result = subprocess.run(command, capture_output=True, text=True, check=True)
        output = self.directory / "mute-diag-initramfs.cpio"
        expected = PACKER.pack(self.directory)
        self.assertEqual(output.read_bytes(), expected)
        self.assertIn("/init and /owner_mute_diag.ko; fixed console/directories", result.stdout)
        (self.directory / PACKER.MODULE_NAME).write_bytes(b"invalid")
        failed = subprocess.run(command, capture_output=True, text=True)
        self.assertNotEqual(failed.returncode, 0)
        self.assertEqual(output.read_bytes(), expected)
        output.unlink()
        failed = subprocess.run(command, capture_output=True, text=True)
        self.assertNotEqual(failed.returncode, 0)
        self.assertFalse(output.exists())

    def test_size_limits(self):
        for name, limit in ((PACKER.MODULE_NAME, PACKER.MODULE_LIMIT), (PACKER.INIT_NAME, PACKER.INIT_LIMIT)):
            path = self.directory / name
            for size in (0, limit + 1):
                with self.subTest(name=name, size=size):
                    with path.open("wb") as stream: stream.truncate(size)
                    with self.assertRaises(ValueError): PACKER.pack(self.directory)
            self.write()

    def test_exact_upper_size_limits(self):
        for name, limit in ((PACKER.MODULE_NAME, PACKER.MODULE_LIMIT), (PACKER.INIT_NAME, PACKER.INIT_LIMIT)):
            with self.subTest(name=name):
                with (self.directory / name).open("ab") as stream:
                    stream.truncate(limit)
                rows = entries(PACKER.pack(self.directory))
                expected = "init" if name == PACKER.INIT_NAME else PACKER.MODULE_NAME
                self.assertEqual(len(next(r[2] for r in rows if r[0] == expected)), limit)
                self.write()

    def test_wrong_elf_header_and_truncation(self):
        mutations = [(0, b"nope"), (4, b"\x02"), (5, b"\x02"), (6, b"\x00"),
                     (16, struct.pack("<H", 3)), (18, struct.pack("<H", 183)),
                     (20, struct.pack("<I", 0)), (40, struct.pack("<H", 64))]
        for image, kind in ((self.init, 2), (self.module, 1)):
            for at, replacement in mutations:
                with self.subTest(kind=kind, at=at):
                    bad = image.copy(); bad[at:at + len(replacement)] = replacement
                    with self.assertRaises(ValueError): PACKER.validate_elf(bad, kind)
            for size in (0, 7, 51, 52, len(image) - 1):
                with self.subTest(kind=kind, size=size), self.assertRaises(ValueError):
                    PACKER.validate_elf(image[:size], kind)
        with self.assertRaises(ValueError): PACKER.validate_elf(self.init, 1)
        with self.assertRaises(ValueError): PACKER.validate_elf(self.module, 2)

    def test_init_program_table_and_static_entry(self):
        changes = [(24, 0x80000000, "I"), (28, 0xfffffff0, "I"), (42, 31, "H"),
                   (44, 0xffff, "H"), (52, 3, "I"), (52, 2, "I"),
                   (56, 0xfffffffc, "I"), (68, 89, "I"), (72, 87, "I"),
                   (76, 4, "I"), (80, 3, "I")]
        for at, value, fmt in changes:
            with self.subTest(at=at, value=value):
                bad = self.init.copy(); struct.pack_into("<" + fmt, bad, at, value)
                with self.assertRaises(ValueError): PACKER.validate_elf(bad, 2)
        thumb = self.init.copy(); struct.pack_into("<I", thumb, 24, 0x10055)
        PACKER.validate_elf(thumb, 2)

    def test_module_sections_names_and_ranges(self):
        changes = [(24, 1, "I"), (32, 0xfffffff0, "I"), (46, 39, "H"),
                   (48, 0, "H"), (50, 3, "H"), (50, 0xffff, "H"),
                   (52, 1, "I"), (96, 1, "I"), (108, 0xfffffff0, "I"),
                   (112, 0, "I"), (132, 99, "I"), (156, 3, "I"),
                   (164, 3, "I"), (168, 3, "I"), (172, 0x41414141, "I")]
        for at, value, fmt in changes:
            with self.subTest(at=at, value=value):
                bad = self.module.copy(); struct.pack_into("<" + fmt, bad, at, value)
                with self.assertRaises(ValueError): PACKER.validate_elf(bad, 1)
        nobits = self.module.copy()
        struct.pack_into("<I", nobits, 136, 8)
        struct.pack_into("<I", nobits, 148, 0xfffffff0)
        PACKER.validate_elf(nobits, 1)  # NOBITS has no file payload.


if __name__ == "__main__": unittest.main(verbosity=2)
