#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Synthetic offline assembler tests; no vendor payload or live readiness proof.

Fixtures encode standard binary formats independently. Synthetic success may
replace only the audited module hash, never device/boot validation functions.
Stored LZO blocks exercise framing and Image equality, not compressed decoding.
"""
import copy
import contextlib
import gzip
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zlib

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
RUN = "0123456789abcdef0123456789abcdef"
USB_TRIAL = "123456789abcdef0123456789abcdef0"
TAG = "23456789abcdef0123456789abcdef01"
BOOT = "01234567-89ab-cdef-0123-456789abcdef"
NOW = 1800000000


def sha(data):
    return hashlib.sha256(data).hexdigest()


def be32(*values):
    return struct.pack(">" + "I" * len(values), *values)


def encode_fdt(root, reservations=()):
    """root=(name, [(property, bytes), ...], [child, ...]); duplicate-capable."""
    strings, offsets, tokens = bytearray(), {}, bytearray()

    def align(data):
        return data + bytes(-len(data) % 4)

    def emit(node):
        name, properties, children = node
        tokens.extend(be32(1) + align(name.encode("ascii") + b"\0"))
        for name, value in properties:
            if name not in offsets:
                offsets[name] = len(strings)
                strings.extend(name.encode("ascii") + b"\0")
            tokens.extend(be32(3, len(value), offsets[name]) + align(value))
        for child in children:
            emit(child)
        tokens.extend(be32(2))

    emit(root); tokens.extend(be32(9))
    reserved = b"".join(struct.pack(">QQ", *span) for span in reservations) + bytes(16)
    structure_offset = 40 + len(reserved)
    strings_offset = structure_offset + len(tokens)
    header = be32(0xd00dfeed, strings_offset + len(strings), structure_offset,
                  strings_offset, 40, 17, 16, 0, len(strings), len(tokens))
    return header + reserved + tokens + strings


def elf32(kind, markers=b""):
    """Structurally valid synthetic ARM ELF; it is not a working diagnostic."""
    identity = b"\x7fELF\x01\x01\x01" + bytes(9)
    instruction = struct.pack("<I", 0xe12fff1e)  # Synthetic bx lr.
    if kind == 2:
        code = instruction + markers
        header = identity + struct.pack("<HHIIIIIHHHHHH", 2, 40, 1, 0x10000,
                                        52, 0, 0x05000000, 52, 32, 1, 0, 0, 0)
        program = struct.pack("<8I", 1, 84, 0x10000, 0x10000,
                              len(code), len(code), 5, 4)
        return header + program + code
    names = b"\0.text\0.shstrtab\0"
    prefix = identity + bytes(36) + instruction + names
    section_offset = (len(prefix) + 3) & ~3
    header = identity + struct.pack("<HHIIIIIHHHHHH", 1, 40, 1, 0, 0,
                                    section_offset, 0x05000000, 52, 0, 0, 40, 3, 2)
    prefix = header + prefix[52:] + bytes(section_offset - len(prefix))
    sections = bytes(40)
    sections += struct.pack("<10I", 1, 1, 6, 0, 52, 4, 0, 0, 4, 0)
    sections += struct.pack("<10I", 7, 3, 0, 0, 56, len(names), 0, 0, 1, 0)
    return prefix + sections


def newc_entry(name, data=b"", mode=0o100755, major=0, minor=0, inode=1):
    name = name.encode("ascii") + b"\0"
    values = (inode, mode, 0, 0, 1, 0, len(data), 0, 0, major, minor, len(name), 0)
    result = b"070701" + b"".join(f"{value:08x}".encode() for value in values) + name
    result += bytes(-len(result) % 4)
    result += data + bytes(-len(data) % 4)
    return result


def newc_archive(init, module):
    result = newc_entry("dev", mode=0o40755, inode=1)
    result += newc_entry("sys", mode=0o40755, inode=2)
    result += newc_entry("dev/console", mode=0o20600, major=5, minor=1, inode=3)
    result += newc_entry("init", init, inode=4)
    result += newc_entry("owner_mute_diag.ko", module, mode=0o100644, inode=5)
    result += newc_entry("TRAILER!!!", mode=0, inode=6)
    return result + bytes(-len(result) % 512)


def stored_lzop(image):
    """A single independently encoded stored block with Adler-32 checksums."""
    header = struct.pack(">HHHBBIIII", 0x1030, 0x20a0, 0x0940,
                         1, 3, 1, 0, 0, 0) + b"\0"
    frame = b"\x89LZO\0\r\n\x1a\n" + header + be32(zlib.adler32(header) & 0xffffffff)
    frame += be32(len(image), len(image), zlib.adler32(image) & 0xffffffff)
    return frame + image + be32(0) + struct.pack("<I", len(image))


def fnv32(data):
    value = 0x811c9dc5
    for byte in data:
        value = ((value ^ byte) * 0x01000193) & 0xffffffff
    return value


def arm_mov32(register, value):
    words = []
    for base, half in ((0xe3000000, value & 0xffff), (0xe3400000, value >> 16)):
        words.append(base | register << 12 | (half & 0xf000) << 4 | (half & 0xfff))
    return struct.pack("<II", *words)


def load_assembler():
    spec = importlib.util.spec_from_file_location("tested_mute_assembler", HERE / "assemble_mute.py")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


class Fixture:
    """Consistent synthetic files, captured fields and trusted-input manifests."""
    def __init__(self):
        self.blobs = {}
        self.build = {"schema": "mg186-mute-build-v1", "boot_id": BOOT,
                      "run": RUN, "usb_trial": USB_TRIAL, "artifacts": {}}
        self.capture = {"schema": "mg186-mute-capture-v1", "kind": "captured",
                        "boot_id": BOOT, "run": RUN, "usb_trial": USB_TRIAL, "tag": TAG,
                        "captured_at": NOW - 10, "expires_at": NOW + 90,
                        "artifacts": {}, "supplemental_spans": []}
        markers = RUN.encode() + b"\0" + USB_TRIAL.encode() + b"\0"
        markers += b"arm=1\0/owner_mute_diag.ko\0"
        init, module = elf32(2, markers), elf32(1)
        archive = newc_archive(init, module)
        compressed = gzip.compress(archive, mtime=0)
        image = bytearray(0x4000)
        image[0x1000:0x1000 + len(compressed)] = compressed
        struct.pack_into("<I", image, 0x800, len(compressed))
        self.put("init", init); self.put("module", module)
        self.put("initramfs", archive); self.put("image", bytes(image))
        self.put("kernel_symbols", b"c1008000 T _text\nc1010000 B _end\nc1004000 B swapper_pg_dir\n"
                 b"c1009000 D __initramfs_start\nc1008800 D __initramfs_size\n")
        self.put("config", b"CONFIG_KERNEL_LZO=y\nCONFIG_ARM_APPENDED_DTB=y\n"
                 b"# CONFIG_MMC is not set\n# CONFIG_BT is not set\n"
                 b"# CONFIG_ARM_ATAG_DTB_COMPAT is not set\n")
        self.log = 0x18000000
        payload = stored_lzop(bytes(image))
        first, last = 0x100, 0x100 + len(payload)
        zimage = bytearray(last + 64)
        zimage[first:last] = payload
        struct.pack_into("<III", zimage, 0x24, 0x016f2818, 0, len(zimage))
        end = (len(zimage) + 7) & ~7
        struct.pack_into("<I", zimage, 0x80 + 28, end + 4096)
        bindings = []
        for index, (role, value) in enumerate((
                ("log", self.log), ("log_end", self.log + 65536),
                ("entry", 0x01008000), ("image_size", len(image)),
                ("image_fnv32", fnv32(image)), ("log_quarter_plus512", (self.log >> 2) + 512))):
            offset = 0x50 + index * 4
            struct.pack_into("<I", zimage, offset, value)
            bindings.append({"role": role, "encoding": "u32le", "offset": offset, "addend": 0})
        self.payload_span = (first, last)
        self.build["decompressor"] = {
            "profile": "mg186-mute-atag-off-v1", "log_physical": self.log,
            "heap_bytes": 65536, "stack_bytes": 4096,
            "code_spans": [], "binding_sites": bindings}
        self.put("zimage", bytes(zimage)); self.refresh_code_spans()
        self.put("compressed_symbols", (
            f"00000000 T _text\n{len(zimage):08x} D _edata\n{end:08x} B _end\n"
            f"{first:08x} D input_data\n{last:08x} D input_data_end\n"
            "01008000 A zreladdr\n000000d0 T do_decompress\n"
            "000000e0 T lzo1x_decompress_safe\n00000080 D LC0\n"
            "00004000 A _kernel_bss_size\n").encode())
        self.refresh_replay()
        self.bootargs = (
            "console=ttyMT0,115200 rdinit=/init maxcpus=1 "
            "initcall_blacklist=trusty_driver_init,trusty_fiq_driver_init,tipc_init,trusty_irq_driver_init,trusty_virtio_driver_init "
            "usbpwrgpio=-1:-1,213:1,-1:-1,-1:-1 "
            "usbocgpio=-1:-1,404:0,-1:-1,-1:-1 usbportusing=0,1,1,0")
        self.chosen = ("chosen", [("bootargs", self.bootargs.encode() + b"\0")], [])
        self.tree = ("", [("compatible", b"Mediatek,MT53xx\0"),
                           ("#address-cells", be32(1)), ("#size-cells", be32(1))], [
            self.chosen, ("memory@0", [("device_type", b"memory\0"),
                                      ("reg", be32(0, 0x27000000))], [])])
        self.refresh_dtb()
        snapshot = {"boot_id": BOOT + "\n", "module_loaded": True,
                    "profile": "mg186-stock-low-log-v1\n", "tag": TAG + "\n",
                    "physical": str(self.log) + "\n", "length": "65536\n",
                    "retained": "Y\n", "attempts": "2\n"}
        self.capture["ram_before"] = copy.deepcopy(snapshot)
        self.capture["ram_after"] = copy.deepcopy(snapshot)
        self.put("ram_cached", TAG.encode() * 2048, captured=True)
        self.put("ram_uncached", TAG.encode() * 2048, captured=True)
        self.put("memory_reg", be32(0, 0x27000000), captured=True)
        self.put("usb_marker", USB_TRIAL.encode() + b"\n", captured=True)
        metadata = bytearray(640)
        struct.pack_into("<I", metadata, 0, 0xf0068300)
        planes = (0xf0021100, 0xf0021200, 0xf0021300, 0xf0021900, 0xf0021700)
        struct.pack_into("<5I", metadata, 8, *planes)
        struct.pack_into("<I", metadata, 0x268, 0xd2000000)
        for i in range(5):
            struct.pack_into("<I", metadata, 0x1ac + 32 * i + 24, 120)
        registers = {"0x7c00": 0xf0000002, "0xf0068308": 0, "0xf006830c": 0,
                     hex(0x4000 + 4 * 0xd20): 0x12000002}
        for base in planes:
            registers.update({hex(base): 0x0020c000, hex(base + 0x14): 0, hex(base + 0x24): 0})
        self.capture["registers_before"] = copy.deepcopy(registers)
        self.capture["registers_after"] = copy.deepcopy(registers)
        for name in ("osd_metadata_before", "osd_metadata_after"):
            self.put(name, bytes(metadata), captured=True)
        for name in ("osd_table_before", "osd_table_after"):
            self.put(name, bytes(5760), captured=True)

    def put(self, name, data, captured=False):
        self.blobs[name] = bytes(data)
        records = self.capture["artifacts"] if captured or name in self.capture["artifacts"] else self.build["artifacts"]
        records[name] = {"path": name + ".bin", "bytes": len(data), "sha256": sha(data)}

    def refresh_code_spans(self):
        first, last = self.payload_span
        zimage = self.blobs["zimage"]
        self.build["decompressor"]["code_spans"] = [
            {"start": start, "length": length, "sha256": sha(zimage[start:start + length])}
            for start, length in ((0, first), (last, len(zimage) - last))]

    def refresh_replay(self):
        first, last = self.payload_span
        self.put("replay", json.dumps({
            "schema": "mg186-decompress-replay-v1", "zimage_sha256": sha(self.blobs["zimage"]),
            "payload_sha256": sha(self.blobs["zimage"][first:last]),
            "image_sha256": sha(self.blobs["image"]), "image_bytes": len(self.blobs["image"]),
            "decoder": "actual-arm-do_decompress", "verifier_sha256": sha(b"synthetic stored-block fixture only")},
            sort_keys=True).encode())

    def refresh_dtb(self):
        self.put("base_dtb", encode_fdt(self.tree))

    def property(self, name, value):
        self.chosen[1][:] = [(key, data) for key, data in self.chosen[1] if key != name]
        if value is not None:
            self.chosen[1].append((name, value))
        self.refresh_dtb()

    def rebuild_embedded_archive(self):
        archive = newc_archive(self.blobs["init"], self.blobs["module"])
        zipped = gzip.compress(archive, mtime=0)
        image = bytearray(0x4000)
        image[0x1000:0x1000 + len(zipped)] = zipped
        struct.pack_into("<I", image, 0x800, len(zipped))
        self.put("initramfs", archive); self.put("image", bytes(image))
        first, last = self.payload_span
        zimage = bytearray(self.blobs["zimage"])
        payload = stored_lzop(bytes(image))
        if len(payload) != last - first:
            raise ValueError("Fixture payload changed extent")
        zimage[first:last] = payload
        site = next(site for site in self.build["decompressor"]["binding_sites"] if site["role"] == "image_fnv32")
        struct.pack_into("<I", zimage, site["offset"], fnv32(image))
        self.put("zimage", bytes(zimage)); self.refresh_code_spans(); self.refresh_replay()


class AssemblerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.a = load_assembler()

    def setUp(self):
        self.f = Fixture()

    def assemble(self, fixture=None, **options):
        f = fixture or self.f
        arguments = dict(expected_run=RUN, expected_boot_id=BOOT, expected_tag=TAG, now=NOW)
        arguments.update(options)
        # The only content-trust substitution. All actual byte validators run.
        with mock.patch.object(self.a, "EXPECTED_MODULE_SHA256", sha(f.blobs["module"])):
            return self.a.assemble_bytes(f.build, f.capture, f.blobs, **arguments)

    def reject(self, fixture=None, message=None, **options):
        if message:
            with self.assertRaisesRegex(ValueError, message):
                self.assemble(fixture, **options)
        else:
            with self.assertRaises(ValueError):
                self.assemble(fixture, **options)

    def test_synthetic_success_is_deterministic_and_stays_offline(self):
        before = copy.deepcopy((self.f.build, self.f.capture, self.f.blobs))
        package, report = self.assemble()
        self.assertEqual((package, report), self.assemble())
        self.assertEqual((self.f.build, self.f.capture, self.f.blobs), before)
        self.assertEqual(package[:len(self.f.blobs["zimage"])], self.f.blobs["zimage"])
        self.assertEqual(report["sha256"], sha(package))
        self.assertEqual(report["DTB_offset"], len(self.f.blobs["zimage"]))
        for name in ("launch_ready", "hardware_access", "protected_inventory_complete",
                     "layout_and_exclusive_lifetime_verified", "physical_retention_verified"):
            self.assertIs(report[name], False)
        self.assertTrue(report["live_review_pending"])
        self.assertEqual(report["lzo_framing"]["compressed_blocks"], 0)
        self.assertEqual(report["lzo_framing"]["stored_blocks_compared_directly"], 1)
        self.assertEqual(report["stage_bytes"], 4 * 1024 * 1024)
        self.assertLessEqual(report["required_stage_footprint"], report["stage_bytes"])
        final = self.a.DT.parse(package[report["DTB_offset"]:])
        self.assertIn((self.f.log, 65536), final.reservations)
        self.assertEqual(final.nodes()["/memory@0"].props["reg"], self.f.blobs["memory_reg"])

    def test_real_module_pin_rejects_synthetic_module(self):
        with self.assertRaisesRegex(ValueError, "Unreviewed mute diagnostic module"):
            self.a.assemble_bytes(self.f.build, self.f.capture, self.f.blobs,
                                  expected_run=RUN, expected_boot_id=BOOT, expected_tag=TAG, now=NOW)

    def test_mixed_identities_reject_even_in_rehearsal(self):
        mutations = (
            lambda f: f.build.update(run="f" * 32),
            lambda f: f.capture.update(boot_id="ffffffff-ffff-ffff-ffff-ffffffffffff"),
            lambda f: f.capture.update(tag="f" * 32),
            lambda f: f.build.update(usb_trial="f" * 32),
            lambda f: f.capture["ram_after"].update(tag="f" * 32 + "\n"),
            lambda f: f.capture["ram_before"].update(profile="unsupported-profile\n"),
            lambda f: f.capture["ram_after"].update(retained="N\n"),
        )
        for index, change in enumerate(mutations):
            with self.subTest(mutation=index):
                f = Fixture(); change(f); self.reject(f)
                f.capture["kind"] = "rehearsal"
                self.reject(f, rehearsal=True)

    def test_freshness_and_rehearsal_are_distinct(self):
        self.reject(now=NOW + 91)
        self.reject(now=NOW - 11)
        self.reject(rehearsal=True)
        self.f.capture["kind"] = "rehearsal"
        self.reject()
        package, report = self.assemble(rehearsal=True, now=NOW + 100000)
        self.assertTrue(package)
        self.assertEqual(report["status"], "OFFLINE_REHEARSAL")
        self.assertFalse(report["launch_ready"])
        self.f.capture["expires_at"] = self.f.capture["captured_at"] + 301
        self.reject(rehearsal=True)

    def test_whole_logger_readback_profile_and_system_ram(self):
        changed = bytearray(self.f.blobs["ram_uncached"]); changed[-1] ^= 1
        self.f.put("ram_uncached", changed, captured=True)
        self.reject(message="Uncached full-block")
        self.f = Fixture()
        self.f.capture["ram_before"]["length"] = self.f.capture["ram_after"]["length"] = "32768\n"
        self.reject(message="allocation size")
        self.f = Fixture(); self.f.put("memory_reg", be32(0, self.f.log + 32768), captured=True)
        self.reject(message="Logger is outside")

    def test_artifact_integrity_inventory_and_paths(self):
        mutations = (
            lambda f: f.blobs.update(image=f.blobs["image"] + b"x"),
            lambda f: f.build["artifacts"]["image"].update(sha256="0" * 64),
            lambda f: f.capture["artifacts"]["ram_cached"].update(path="../escape"),
            lambda f: f.build["artifacts"]["image"].update(path="/absolute"),
            lambda f: f.blobs.update(unexpected=b"extra"),
        )
        for index, change in enumerate(mutations):
            with self.subTest(mutation=index):
                f = Fixture(); change(f); self.reject(f)

    def test_template_conversion_has_strict_final_dt(self):
        for name, value in (("linux,initrd-start", be32(0x20000000)),
                            ("linux,initrd-end", be32(0x21000000)),
                            ("owner,clock-meter-profile", b"old-clock\0"),
                            ("owner,display-test", b"old-display\0"),
                            ("owner,mute-profile", b"old-profile\0")):
            self.f.property(name, value)
        self.f.property("bootargs", b"console=ttyMT0,115200 vmalloc=512mb\0")
        package, report = self.assemble()
        chosen = self.a.DT.parse(package[report["DTB_offset"]:]).nodes()["/chosen"].props
        self.assertEqual(chosen["owner,mute-profile"], b"v505g9-mute-diagnostic-v1\0")
        for name in ("linux,initrd-start", "linux,initrd-end", "owner,clock-meter-profile", "owner,display-test"):
            self.assertNotIn(name, chosen)
        args = chosen["bootargs"][:-1].decode().split()
        self.assertEqual(sum(arg.startswith("maxcpus=") for arg in args), 1)
        for arg in ("maxcpus=1", "vmalloc=384M", "rdinit=/init",
                    "usbpwrgpio=-1:-1,213:1,-1:-1,-1:-1",
                    "usbocgpio=-1:-1,404:0,-1:-1,-1:-1", "usbportusing=0,1,1,0"):
            self.assertIn(arg, args)
        changes = report["DT_changes"]
        for name in ("linux,initrd-start", "linux,initrd-end", "owner,clock-meter-profile", "owner,display-test"):
            self.assertIn(name, changes["removed_chosen_properties"])
        for name in ("usbpwrgpio", "usbocgpio", "usbportusing", "maxcpus"):
            self.assertIn(name, changes["inserted_boot_arguments"])

    def test_conflicting_duplicate_and_unknown_boot_policy_rejected(self):
        bad_args = (
            self.f.bootargs + " maxcpus=1", self.f.bootargs.replace("maxcpus=1", "maxcpus=2"),
            self.f.bootargs.replace("usbportusing=0,1,1,0", "usbportusing=1,1,1,1"),
            self.f.bootargs + " init=/bin/sh", self.f.bootargs + " mem=512M",
            self.f.bootargs + " usbpwrgpio=-1:-1,213:1,-1:-1,-1:-1",
        )
        for args in bad_args:
            with self.subTest(args=args):
                f = Fixture(); f.property("bootargs", args.encode() + b"\0"); self.reject(f)
        self.f.property("owner,unreviewed-mode", b"yes\0"); self.reject()

    def test_fdt_grammar_geometry_and_protected_reservations(self):
        f = Fixture(); f.chosen[1].append(("bootargs", b"duplicate\0")); f.refresh_dtb(); self.reject(f)
        f = Fixture(); f.tree[1][1] = ("#address-cells", be32(2)); f.refresh_dtb(); self.reject(f)
        f = Fixture(); f.put("base_dtb", f.blobs["base_dtb"] + b"trailing"); self.reject(f)
        f = Fixture(); f.put("base_dtb", encode_fdt(f.tree, [(f.log + 0xf000, 4096)]))
        self.reject(f, message="Logger overlaps")

    def test_cpio_elf_and_pid1_binding_use_real_bytes(self):
        f = Fixture(); f.put("initramfs", f.blobs["initramfs"] + bytes(512)); self.reject(f, message="Noncanonical")
        f = Fixture(); f.put("init", b"not-ELF"); self.reject(f, message="ELF")
        for old, new in ((RUN.encode(), b"f" * 32), (b"arm=1\0", b"arm=2\0")):
            f = Fixture(); f.put("init", f.blobs["init"].replace(old, new)); f.rebuild_embedded_archive()
            self.reject(f, message="PID1")

    def test_embedded_gzip_must_be_exact_single_member(self):
        image = bytearray(self.f.blobs["image"])
        length = struct.unpack_from("<I", image, 0x800)[0]
        extra = gzip.compress(b"", mtime=0)
        image[0x1000 + length:0x1000 + length + len(extra)] = extra
        struct.pack_into("<I", image, 0x800, length + len(extra))
        self.f.put("image", image)
        self.reject(message="exact gzip member")

    def test_linked_layout_and_new_atag_off_profile(self):
        mutations = (
            lambda f: f.put("kernel_symbols", f.blobs["kernel_symbols"] + b"c100a000 T restore_blTimer\n"),
            lambda f: f.put("kernel_symbols", f.blobs["kernel_symbols"] + b"c1008000 T _text\n"),
            lambda f: f.put("kernel_symbols", f.blobs["kernel_symbols"].replace(b"c1010000 B _end", b"c1800000 B _end")),
            lambda f: f.put("config", f.blobs["config"].replace(b"# CONFIG_ARM_ATAG_DTB_COMPAT is not set", b"CONFIG_ARM_ATAG_DTB_COMPAT=y")),
            lambda f: f.put("config", f.blobs["config"].replace(b"# CONFIG_MMC is not set", b"CONFIG_MMC=y")),
            lambda f: f.put("compressed_symbols", f.blobs["compressed_symbols"] + b"000000c0 T atags_to_fdt\n"),
            lambda f: f.build["decompressor"].update(profile="archived-atag-on"),
        )
        for index, change in enumerate(mutations):
            with self.subTest(mutation=index):
                f = Fixture(); change(f); self.reject(f)
                f.capture["kind"] = "rehearsal"; self.reject(f, rehearsal=True)

    def test_typed_decompressor_bindings_and_code_identity(self):
        for kind in ("wrong-value", "missing-role", "overlap", "in-payload", "unbound-code"):
            with self.subTest(kind=kind):
                f = Fixture(); sites = f.build["decompressor"]["binding_sites"]
                if kind == "missing-role": sites.pop()
                elif kind == "overlap": sites[1]["offset"] = sites[0]["offset"]
                elif kind == "in-payload": sites[0]["offset"] = f.payload_span[0]
                else:
                    data = bytearray(f.blobs["zimage"])
                    data[sites[0]["offset"] if kind == "wrong-value" else 0x70] ^= 1
                    f.put("zimage", data)
                    if kind == "wrong-value": f.refresh_code_spans(); f.refresh_replay()
                self.reject(f)
        f = Fixture(); site = f.build["decompressor"]["binding_sites"][0]
        site.update(encoding="arm_mov32", offset=0xa0)
        data = bytearray(f.blobs["zimage"]); data[0xa0:0xa8] = arm_mov32(7, f.log)
        f.put("zimage", data); f.refresh_code_spans(); f.refresh_replay()
        self.assemble(f)
        data[0xa6] ^= 1  # Corrupt an immediate; pins alone cannot authorize it.
        f.put("zimage", data); f.refresh_code_spans(); f.refresh_replay(); self.reject(f)

    def test_zimage_header_stack_and_runtime_footprint(self):
        for offset in (0x24, 0x28, 0x2c, 0x80 + 28):
            with self.subTest(offset=offset):
                f = Fixture(); data = bytearray(f.blobs["zimage"]); data[offset] ^= 1
                f.put("zimage", data); f.refresh_code_spans(); f.refresh_replay(); self.reject(f)
        f = Fixture()
        old_end = (len(f.blobs["zimage"]) + 7) & ~7
        f.put("compressed_symbols", f.blobs["compressed_symbols"].replace(
            f"{old_end:08x} B _end".encode(), b"003ff000 B _end"))
        data = bytearray(f.blobs["zimage"]); struct.pack_into("<I", data, 0x9c, 0x400000)
        f.put("zimage", data); f.refresh_code_spans(); f.refresh_replay()
        self.reject(f, message="staging")

    def test_lzop_framing_checksums_output_and_size_trailer(self):
        image = self.f.blobs["image"]; valid = stored_lzop(image)
        for kind in ("header-checksum", "output-checksum", "oversized-block", "stored-byte", "trailer", "extra", "truncated"):
            with self.subTest(kind=kind):
                raw = bytearray(valid)
                if kind == "header-checksum": raw[34] ^= 1
                elif kind == "output-checksum": raw[46] ^= 1
                elif kind == "oversized-block": struct.pack_into(">I", raw, 38, 0x40001)
                elif kind == "stored-byte": raw[50] ^= 1
                elif kind == "trailer": raw[-1] ^= 1
                elif kind == "extra": raw += b"x"
                else: del raw[-1]
                with self.assertRaises(ValueError): self.a.parse_lzop(bytes(raw), image)

    def test_independent_replay_tuple_rejects_mismatch_and_boolean_shortcut(self):
        for kind in ("image", "zimage", "extra-boolean"):
            with self.subTest(kind=kind):
                f = Fixture(); replay = json.loads(f.blobs["replay"])
                if kind == "extra-boolean": replay["passed"] = True
                else: replay[kind + "_sha256"] = "0" * 64
                f.put("replay", json.dumps(replay).encode()); self.reject(f)

    def test_full_logger_overlap_and_bounded_protected_union(self):
        for start in (self.f.log, self.f.log + 0xf000):
            f = Fixture(); f.capture["supplemental_spans"] = [
                {"name": "last-page", "kind": "module", "start": start, "length": 4096}]
            self.reject(f, message="Logger overlaps")
        f = Fixture(); f.capture["supplemental_spans"] = [
            {"name": "before", "kind": "other", "start": f.log - 4096, "length": 4096},
            {"name": "after", "kind": "other", "start": f.log + 65536, "length": 4096}]
        self.assemble(f)
        f = Fixture(); f.capture["supplemental_spans"] = [
            {"name": f"extra-{i}", "kind": "audio", "start": 0x20000000 + i * 8192, "length": 4096}
            for i in range(17)]
        self.reject(f, message="capacity")

    def test_osd_stability_geometry_translation_and_allowed_vsync_bit(self):
        f = Fixture(); f.capture["registers_after"]["0xf0021100"] ^= 1 << 24; self.assemble(f)
        changes = (
            lambda f: f.capture["registers_after"].update({"0xf0021100": 0x0020c001}),
            lambda f: f.capture["registers_before"].pop("0xf0068308"),
            lambda f: f.capture["registers_before"].update({"0x7480": 0x13000002}),
            lambda f: f.put("osd_table_after", b"x" + f.blobs["osd_table_after"][1:], captured=True),
        )
        for index, change in enumerate(changes):
            with self.subTest(mutation=index):
                f = Fixture(); change(f); self.reject(f)
        f = Fixture()
        for stage in ("registers_before", "registers_after"):
            f.capture[stage]["0xf0068308"] = 1
        self.reject(f, message="translation")

    def test_active_osd_descriptor_is_bound_to_both_hardware_addresses(self):
        f = Fixture()
        metadata = bytearray(f.blobs["osd_metadata_before"])
        struct.pack_into("<I", metadata, 0x1ac + 24, 0)
        table = bytearray(f.blobs["osd_table_before"])
        bitmap = 0x471f5000
        struct.pack_into("<12I", table, 0, 0xe0000000, 0x40000000 | (bitmap >> 4),
                         0xe4ff01e0, 0, 0, 0x10001000, 0, 0, 0,
                         0x04380780, 0x438, 0x780)
        for stage in ("before", "after"):
            f.put("osd_metadata_" + stage, metadata, captured=True)
            f.put("osd_table_" + stage, table, captured=True)
            f.capture["registers_" + stage].update({
                "0xf0021100": 0x0020c001, "0xf0021114": 0x12000000 >> 4,
                "0xf0021124": bitmap >> 4})
        _, report = self.assemble(f)
        surface = next(s for s in report["protected_sources"] if s["kind"] == "osd_bitmap")
        self.assertEqual(surface["start"], bitmap)
        self.assertGreaterEqual(surface["length"], 7680 * 1080)
        for register in ("0xf0021114", "0xf0021124"):
            bad = copy.deepcopy(f)
            for stage in ("registers_before", "registers_after"):
                bad.capture[stage][register] += 1
            self.reject(bad, message="hardware/descriptor")

    def test_supplemental_owned_spans_remain_reserved_in_final_tree(self):
        self.f.capture["supplemental_spans"] = [
            {"name": "audio-owned", "kind": "audio", "start": 0x14000000, "length": 8192},
            {"name": "module-owned", "kind": "module", "start": 0x15000000, "length": 4096}]
        package, report = self.assemble()
        final = self.a.DT.parse(package[report["DTB_offset"]:])
        for item in self.f.capture["supplemental_spans"]:
            self.assertIn((item["start"], item["length"]), final.reservations)
        self.assertEqual(report["DT_changes"]["supplemental_reservations_added"],
                         [{k: item[k] for k in ("name", "start", "length")}
                          for item in self.f.capture["supplemental_spans"]])
        self.assertFalse(report["protected_inventory_complete"])
        self.assertFalse(report["launch_ready"])
        encode, calls = self.a.DT.Tree.encode, []

        def lose_last_reservation(tree):
            calls.append(1)
            original = list(tree.reservations)
            if len(calls) == 2: tree.reservations.pop()
            try: return encode(tree)
            finally: tree.reservations[:] = original

        # Explicit last-encode fault: final reserve-map inspection must catch it.
        with mock.patch.object(self.a.DT.Tree, "encode", lose_last_reservation):
            self.reject(message="Final serializer")
        self.assertEqual(len(calls), 2)

    def test_final_bootargs_serialization_fault_is_rejected(self):
        # A modeled encoder fault tests the post-serialization contract. It is
        # not a supported input or an alternate success validator.
        encode = self.a.DT.Tree.encode
        for encoding in (1, 2):
            for fault in ("missing-usb", "wrong-usb", "duplicate-maxcpus"):
                calls = []

                def faulty_encode(tree):
                    calls.append(1)
                    if len(calls) != encoding: return encode(tree)
                    chosen = tree.nodes()["/chosen"].props
                    original = chosen["bootargs"]
                    text = original[:-1].decode("ascii")
                    if fault == "missing-usb":
                        text = text.replace("usbportusing=0,1,1,0", "").replace("  ", " ")
                    elif fault == "wrong-usb":
                        text = text.replace("usbportusing=0,1,1,0", "usbportusing=1,1,1,1")
                    else:
                        text += " maxcpus=1"
                    chosen["bootargs"] = text.encode("ascii") + b"\0"
                    try: return encode(tree)
                    finally: chosen["bootargs"] = original

                with self.subTest(fault=fault, encoding=encoding), \
                        mock.patch.object(self.a.DT.Tree, "encode", faulty_encode):
                    self.reject()
                self.assertEqual(len(calls), encoding)


class FilesystemTests(unittest.TestCase):
    """Real local I/O, with labeled faults; no device or successful real pin."""
    @classmethod
    def setUpClass(cls):
        cls.a = load_assembler()

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.directory = Path(self.temporary.name)
        self.f = Fixture()
        self.f.capture["kind"] = "rehearsal"
        for name, raw in self.f.blobs.items():
            (self.directory / (name + ".bin")).write_bytes(raw)
        for name, value in (("build", self.f.build), ("capture", self.f.capture)):
            (self.directory / (name + ".json")).write_text(json.dumps(value, sort_keys=True))

    def arguments(self, output, **overrides):
        arguments = {
            "build": str(self.directory / "build.json"),
            "capture": str(self.directory / "capture.json"), "output": str(output),
            "build-sha256": sha((self.directory / "build.json").read_bytes()),
            "capture-sha256": sha((self.directory / "capture.json").read_bytes()),
            "run": RUN, "boot-id": BOOT, "tag": TAG}
        arguments.update(overrides)
        return [part for name, value in arguments.items() for part in ("--" + name, value)] + ["--rehearsal"]

    def package(self):
        with mock.patch.object(self.a, "EXPECTED_MODULE_SHA256", sha(self.f.blobs["module"])):
            return self.a.assemble_bytes(self.f.build, self.f.capture, self.f.blobs,
                expected_run=RUN, expected_boot_id=BOOT, expected_tag=TAG, now=NOW, rehearsal=True)

    def fingerprints(self):
        return {p.name: (sha(p.read_bytes()), p.stat().st_mtime_ns)
                for p in self.directory.iterdir() if p.is_file()}

    def test_cli_synthetic_rehearsal_publishes_and_preserves_inputs(self):
        output = self.directory / "new-output"
        before = self.fingerprints()
        stdout = io.StringIO()
        with mock.patch.object(self.a, "EXPECTED_MODULE_SHA256", sha(self.f.blobs["module"])), \
                mock.patch.object(sys, "argv", [str(HERE / "assemble_mute.py")] + self.arguments(output)), \
                contextlib.redirect_stdout(stdout):
            self.a.main()
        self.assertEqual(before, self.fingerprints())
        self.assertEqual({p.name for p in output.iterdir()}, {"zImage-mute", "package.json"})
        report = json.loads((output / "package.json").read_text())
        self.assertEqual(report["status"], "OFFLINE_REHEARSAL")
        self.assertFalse(report["launch_ready"])
        self.assertFalse(report["hardware_access"])
        self.assertEqual(report["sha256"], sha((output / "zImage-mute").read_bytes()))
        self.assertEqual(report["build_binding_sha256"], before["build.json"][0])
        self.assertIn("launch_ready=false", stdout.getvalue())

    def test_subprocess_cli_pins_hold_under_normal_and_optimized_python(self):
        for optimize in (False, True):
            for refusal in ("json-pin", "module-pin"):
                with self.subTest(optimize=optimize, refusal=refusal):
                    output = self.directory / (str(optimize) + refusal)
                    override = {"build-sha256": "0" * 64} if refusal == "json-pin" else {}
                    command = [sys.executable, "-B"] + (["-O"] if optimize else [])
                    command += [str(HERE / "assemble_mute.py")] + self.arguments(output, **override)
                    result = subprocess.run(command, capture_output=True, text=True, timeout=15)
                    self.assertEqual(result.returncode, 1, result.stderr)
                    self.assertIn("Refused:", result.stderr)
                    self.assertIn("JSON pin" if refusal == "json-pin" else "module", result.stderr)
                    self.assertFalse(output.exists())

    def test_output_file_directory_and_symlink_collisions_preserve_bytes(self):
        package, report = self.package()
        existing = self.directory / "existing"
        existing.write_bytes(b"keep original")
        folder = self.directory / "folder"; folder.mkdir()
        (folder / "keep").write_bytes(b"keep child")
        live_link = self.directory / "live-link"; live_link.symlink_to(folder)
        broken_link = self.directory / "broken-link"; broken_link.symlink_to(self.directory / "absent")
        for target in (existing, folder, live_link, broken_link):
            with self.subTest(target=target.name), self.assertRaises(OSError):
                self.a.publish(target, package, report)
        self.assertEqual(existing.read_bytes(), b"keep original")
        self.assertEqual((folder / "keep").read_bytes(), b"keep child")
        self.assertEqual({p.name for p in folder.iterdir()}, {"keep"})
        self.assertTrue(live_link.is_symlink()); self.assertTrue(broken_link.is_symlink())
        self.assertFalse((self.directory / "absent").exists())

    def test_partial_output_failures_remain_incomplete_and_are_not_retried(self):
        package, report = self.package()
        before = self.fingerprints()
        real_open = Path.open
        for failed_name in ("zImage-mute", "package.json"):
            with self.subTest(failed_name=failed_name):
                output = self.directory / ("partial-" + failed_name)
                calls = []

                class FailingWriter:
                    def __init__(self, stream): self.stream = stream
                    def __enter__(self): return self
                    def __exit__(self, *args): self.stream.close()
                    def write(self, value):
                        calls.append(len(value))
                        self.stream.write(value[:1]); self.stream.flush()
                        raise OSError("modeled storage failure after partial write")

                def failing_open(path, *args, **kwargs):
                    stream = real_open(path, *args, **kwargs)
                    if path == output / failed_name: return FailingWriter(stream)
                    return stream

                with mock.patch.object(Path, "open", failing_open), self.assertRaises(OSError):
                    self.a.publish(output, package, report)
                self.assertEqual(len(calls), 1)
                self.assertEqual((output / failed_name).stat().st_size, 1)
                if failed_name == "zImage-mute":
                    self.assertFalse((output / "package.json").exists())
                else:
                    self.assertEqual((output / "zImage-mute").read_bytes(), package)
                    with self.assertRaises(ValueError):
                        json.loads((output / "package.json").read_text())
                with self.assertRaises(OSError): self.a.publish(output, package, report)
                self.assertEqual((output / failed_name).stat().st_size, 1)
        self.assertEqual(before, self.fingerprints())

    def test_exclusive_binary_create_rejects_intervening_file(self):
        package, report = self.package()
        output = self.directory / "intervening"
        real_open = Path.open

        def intervening_open(path, *args, **kwargs):
            if path == output / "zImage-mute" and args and args[0] == "xb":
                with real_open(path, "wb") as stream: stream.write(b"intervening bytes")
            return real_open(path, *args, **kwargs)

        with mock.patch.object(Path, "open", intervening_open), self.assertRaises(FileExistsError):
            self.a.publish(output, package, report)
        self.assertEqual((output / "zImage-mute").read_bytes(), b"intervening bytes")
        self.assertFalse((output / "package.json").exists())

    def test_regular_reader_rejects_missing_empty_oversize_and_special_inputs(self):
        empty = self.directory / "empty"; empty.touch()
        too_big = self.directory / "large"; too_big.write_bytes(b"12345")
        folder = self.directory / "directory"; folder.mkdir()
        fifo = self.directory / "fifo"; os.mkfifo(fifo)
        link = self.directory / "link"; link.symlink_to(too_big)
        for target in (self.directory / "missing", empty, too_big, folder, fifo, link):
            with self.subTest(target=target.name), self.assertRaises((OSError, ValueError)):
                self.a.read_regular(target, 4)
        self.assertEqual(self.a.read_regular(too_big, 5), b"12345")

    def test_descriptor_identity_read_fault_and_replacement_close_open_descriptor(self):
        real_open, real_read, real_close = os.open, os.read, os.close
        for failure in ("read-error", "path-replaced", "fifo-at-open"):
            with self.subTest(failure=failure):
                path = self.directory / (failure + ".dat"); path.write_bytes(b"stable bytes")
                opened, closed = [], []

                def controlled_open(target, flags, *args, **kwargs):
                    if Path(target) == path and failure == "fifo-at-open":
                        path.unlink(); os.mkfifo(path)
                    descriptor = real_open(target, flags, *args, **kwargs)
                    opened.append(descriptor)
                    return descriptor

                def controlled_read(descriptor, size):
                    if failure == "read-error": raise OSError("modeled read failure")
                    data = real_read(descriptor, size)
                    if failure == "path-replaced" and data:
                        replacement = path.with_suffix(".new"); replacement.write_bytes(b"stable bytes")
                        replacement.replace(path)
                    return data

                def controlled_close(descriptor):
                    closed.append(descriptor); real_close(descriptor)

                with mock.patch.object(os, "open", controlled_open), \
                        mock.patch.object(os, "read", controlled_read), \
                        mock.patch.object(os, "close", controlled_close), \
                        self.assertRaises((OSError, ValueError)):
                    self.a.read_regular(path)
                self.assertEqual(opened, closed)
                self.assertEqual(len(opened), 1)

    def test_artifact_path_traversal_and_parent_symlink_are_rejected(self):
        real = self.directory / "real"; real.mkdir()
        (real / "item").write_bytes(b"x")
        link = self.directory / "linked"; link.symlink_to(real, target_is_directory=True)
        for relative in ("../item", "/item", "linked/item"):
            record = {"artifacts": {"one": {"path": relative, "bytes": 1, "sha256": sha(b"x")}}}
            with self.subTest(relative=relative), self.assertRaises(ValueError):
                self.a.read_artifacts(record, self.directory, {"one"})

    def test_strict_json_rejects_duplicate_and_nonfinite_values(self):
        for raw in (b'{"a":1,"a":2}', b'{"a":NaN}', b'{"a":Infinity}', b'{"a":-Infinity}'):
            with self.subTest(raw=raw), self.assertRaises(ValueError): self.a.strict_json(raw)


if __name__ == "__main__":
    unittest.main(verbosity=2)
