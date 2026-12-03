#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Synthetic context collection and assembler integration; no SSH or device IO."""
import copy
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest import mock

import collect_tv_context as C
import test_assemble_mute as F

TEXT, BSS = 0xbe000000, 0xbf000000
READERS = {role: {"path": "/tmp/test-" + role, "digest": digit * 64}
           for role, digit in (("metadata", "1"), ("registers", "2"))}
MOUNT, DEVICE = "/tmp/mnt/usb/sda1", "/dev/sda1"
BLOCK = "/sys/devices/platform/usb1/1-1/1-1:1.0/host0/target0:0:0/0:0:0:0/block/sda/sda1"


def synthetic_module(relocation=2):
    """Independent ELF encoding; fake getters are never executed as instructions."""
    names = ["", ".text", ".bss", ".shstrtab", ".strtab", ".symtab", ".rel.text"]
    shstrings = bytearray(b"\0"); offsets = [0]
    for name in names[1:]:
        offsets.append(len(shstrings)); shstrings.extend(name.encode() + b"\0")
    strings = bytearray(b"\0"); text = bytearray(); rel = bytearray()
    symbols = bytearray(16) + struct.pack("<IIIBBH", 0, 0, 0, 3, 0, 2)
    for i, name in enumerate(C.GETTERS):
        at = len(strings); strings.extend(name.encode() + b"\0")
        symbols.extend(struct.pack("<IIIBBH", at, i*8, 8, 0x12, 0, 1))
        text.extend(struct.pack("<II", 0xe59f0000, C.METADATA_OFFSET))
        rel.extend(struct.pack("<II", i*8+4, 1 << 8 | relocation))
    parts = [b"", text, b"", shstrings, strings, symbols, rel]
    output = bytearray(52); headers = [bytes(40)]
    for i in range(1, 7):
        output.extend(bytes(-len(output) % 4)); position = len(output)
        output.extend(parts[i])
        headers.append(struct.pack("<10I", offsets[i], [0, 1, 8, 3, 3, 2, 9][i],
            6 if i == 1 else 3 if i == 2 else 0, 0, position,
            C.METADATA_OFFSET + C.METADATA_BYTES if i == 2 else len(parts[i]),
            4 if i == 5 else 5 if i == 6 else 0, 2 if i == 5 else 1 if i == 6 else 0,
            4, 16 if i == 5 else 8 if i == 6 else 0))
    output.extend(bytes(-len(output) % 4)); section_offset = len(output)
    output.extend(b"".join(headers))
    output[:52] = b"\x7fELF\x01\x01\x01" + bytes(9) + struct.pack(
        "<HHIIIIIHHHHHH", 1, 40, 1, 0, 0, section_offset, 0x05000000, 52, 0, 0, 40, 7, 3)
    return bytes(output)


def factory(data=None):
    data = data if data is not None else synthetic_module()
    with mock.patch.object(C, "FACTORY_SHA256", C.R.sha(data)):
        return C.FactoryLayout(data)


def module_state(boot=F.BOOT, state="live", text=TEXT, bss=BSS):
    return f"{boot}\n{state}\n0x{text:08x}\n0x{bss:08x}\n{boot}\n{state}\n".encode()


class FakeReader:
    kind = "rehearsal"

    def __init__(self, fixture=None):
        self.fixture = fixture or F.Fixture()
        self.calls, self.labels, self.seen, self.overrides = [], [], {}, {}
        self.fail_at = None

    def run(self, argv, *, max_bytes, timeout):
        self.calls.append((list(argv), max_bytes, timeout))
        f = self.fixture
        if argv[0] == "sha256sum":
            role = next(k for k, v in READERS.items() if v["path"] == argv[1])
            label = "hash_" + role
            data = (READERS[role]["digest"] + "  " + argv[1] + "\n").encode()
        elif argv == ["cat", *C.MODULE_PATHS]:
            label, data = "module", module_state()
        elif argv == ["cat", C.MEMORY_PATH]:
            label, data = "memory", f.blobs["memory_reg"]
        elif argv == ["cat", "/proc/mounts"]:
            label, data = "mounts", f"tmpfs /tmp tmpfs rw 0 0\n{DEVICE} {MOUNT} vfat rw,nosuid 0 0\n".encode()
        elif argv == ["readlink", "-f", "/sys/class/block/sda1"]:
            label, data = "block", (BLOCK + "\n").encode()
        elif argv == ["readlink", "-f", "/sys/devices/platform/usb1/1-1/subsystem"]:
            label, data = "subsystem", b"/sys/bus/usb\n"
        elif argv == ["cat", "/sys/devices/platform/usb1/1-1/idVendor"]:
            label, data = "vendor", b"1234\n"
        elif argv == ["cat", MOUNT + "/MG186.ID"]:
            label, data = "marker", f.blobs["usb_marker"]
        elif argv[0] == READERS["metadata"]["path"]:
            address, length = int(argv[1], 16), int(argv[2])
            if TEXT <= address < TEXT + len(C.GETTERS)*8:
                label = "getter_" + str((address - TEXT)//8)
                data = struct.pack("<II", 0xe59f0000, BSS + C.METADATA_OFFSET)
                if length != 8:
                    raise AssertionError("Unexpected getter length")
            elif address == BSS + C.METADATA_OFFSET:
                label = "metadata"
                phase = "after" if self.seen.get(label, 0) else "before"
                data = f.blobs["osd_metadata_" + phase]
            elif address == C.A.word(f.blobs["osd_metadata_before"], 0x268):
                label = "table"
                phase = "after" if self.seen.get(label, 0) else "before"
                data = f.blobs["osd_table_" + phase]
            else:
                raise AssertionError("Unexpected virtual read: " + str(argv))
        elif argv[0] == READERS["registers"]["path"]:
            label = "pgd" if argv[1] == "0x7c00" else "registers"
            phase = "after" if self.seen.get(label, 0) else "before"
            regs = f.capture["registers_" + phase]
            data = "".join(f"{a} {regs[a]:08x}\n" for a in argv[1:]).encode()
        else:
            raise AssertionError("Unexpected command: " + str(argv))
        index = self.seen.get(label, 0); self.seen[label] = index + 1
        self.labels.append((label, index))
        if self.fail_at == len(self.calls) - 1:
            raise TimeoutError("Synthetic transport timeout")
        return self.overrides.get((label, index), data)


class ContextTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name); self.reader = FakeReader()

    def collect(self, **changes):
        args = dict(factory=factory(), expected_boot_id=F.BOOT, expected_usb_trial=F.USB_TRIAL,
            metadata_reader=copy.deepcopy(READERS["metadata"]), register_reader=copy.deepcopy(READERS["registers"]),
            usb_mount=MOUNT, usb_device=DEVICE, wall=lambda: F.NOW, monotonic=lambda: 100)
        args.update(changes)
        return C.collect(self.reader, self.root / "capture", **args)

    def reject(self, exception=ValueError, **changes):
        with self.assertRaises(exception):
            self.collect(**changes)
        self.assertFalse((self.root / "capture/observation.json").exists())
        failure = json.loads((self.root / "capture/failure.json").read_text())
        self.assertFalse(failure["launch_ready"])

    def test_complete_bytes_order_and_explicit_limits(self):
        report = self.collect()
        self.assertEqual(len(self.reader.calls), 38)
        self.assertEqual(self.reader.labels[-1], ("module", 1))
        self.assertEqual(report["kind"], "rehearsal")
        self.assertEqual(report["selected_live_getters_matched"], 12)
        self.assertEqual(report["table_physical"], 0x12000000)
        self.assertEqual(len(report["artifacts"]), 6)
        for key in ("launch_ready", "protected_inventory_complete", "layout_and_exclusive_lifetime_verified", "USB_write_verified"):
            self.assertIs(report[key], False)
        for row in report["files"].values():
            data = (self.root / "capture" / row["path"]).read_bytes()
            self.assertEqual((len(data), C.R.sha(data)), (row["bytes"], row["sha256"]))
        self.assertEqual(json.loads((self.root / "capture/observation.json").read_text()), report)

    def test_real_factory_pin_rejects_synthetic_without_substitution(self):
        with self.assertRaisesRegex(ValueError, "factory module"):
            C.FactoryLayout(synthetic_module())

    def test_relocation_uses_current_sections_and_rejects_unsupported_kind(self):
        f = factory(); sections = {".text": TEXT+4096, ".bss": BSS+8192}
        rows = list(f.getters(sections))
        self.assertEqual(rows[0][1], TEXT+4096)
        self.assertEqual(rows[0][2], struct.pack("<II", 0xe59f0000, BSS+8192+C.METADATA_OFFSET))
        with self.assertRaisesRegex(ValueError, "relocation"):
            list(factory(synthetic_module(28)).getters(sections))

    def test_each_getter_mismatch_stops_before_metadata(self):
        for i in range(12):
            with self.subTest(i=i), tempfile.TemporaryDirectory() as d:
                self.root = Path(d); self.reader = FakeReader()
                self.reader.overrides[("getter_" + str(i), 0)] = bytes(8)
                self.reject()
                self.assertNotIn(("metadata", 0), self.reader.labels)

    def test_module_state_addresses_and_boot_changes_rejected(self):
        for occurrence in (0, 1):
            for raw in (module_state(boot="f"*36), module_state(state="going"),
                        module_state(text=0, bss=0), module_state(bss=BSS+4), b"bad"):
                if occurrence == 0 and raw == module_state(bss=BSS+4):
                    continue
                with self.subTest(occurrence=occurrence, raw=raw[:15]), tempfile.TemporaryDirectory() as d:
                    self.root = Path(d); self.reader = FakeReader()
                    self.reader.overrides[("module", occurrence)] = raw
                    self.reject()

    def test_metadata_bounds_and_map_checks_precede_following_pointer(self):
        for offset, value in ((0, 0), (8, 0), (0x268, 0), (0x268, 0xd2000001), (0x268, 0xe0000000)):
            with self.subTest(offset=offset, value=value), tempfile.TemporaryDirectory() as d:
                self.root = Path(d); self.reader = FakeReader()
                meta = bytearray(self.reader.fixture.blobs["osd_metadata_before"])
                struct.pack_into("<I", meta, offset, value)
                self.reader.overrides[("metadata", 0)] = bytes(meta)
                self.reject()
                self.assertNotIn(("table", 0), self.reader.labels)
        self.root = Path(self.temp.name); self.reader = FakeReader()
        self.reader.fixture.capture["registers_before"]["0x7480"] = 0
        self.reject()
        self.assertNotIn(("table", 0), self.reader.labels)
        self.assertNotIn(("registers", 0), self.reader.labels)

    def test_register_parser_rejects_missing_duplicate_extra_and_malformed(self):
        for raw in (b"", b"0x7c00 1\n0x7c00 2\n", b"0x7c00 1\n0x9999 2\n",
                    b"0x7c00 100000000\n0x7480 2\n", b"0x7c00 -1\n0x7480 2\n"):
            with self.subTest(raw=raw), self.assertRaises(ValueError):
                C.parse_registers(raw, [0x7c00, 0x7480])

    def test_enabled_translation_refuses_table_read(self):
        for key in ("0xf0068308", "0xf006830c"):
            with self.subTest(key=key), tempfile.TemporaryDirectory() as d:
                self.root = Path(d); self.reader = FakeReader()
                self.reader.fixture.capture["registers_before"][key] = 1
                self.reject()
                self.assertNotIn(("table", 0), self.reader.labels)

    def test_changed_memory_metadata_table_and_registers_refuse_success(self):
        for label, raw in (("memory", F.be32(0, 0x26000000)), ("metadata", bytes(640)),
                           ("table", b"x" + bytes(5759))):
            with self.subTest(label=label), tempfile.TemporaryDirectory() as d:
                self.root = Path(d); self.reader = FakeReader()
                self.reader.overrides[(label, 1)] = raw
                self.reject()
        self.root = Path(self.temp.name); self.reader = FakeReader()
        self.reader.fixture.capture["registers_after"]["0xf0021100"] ^= 1
        self.reject()

    def test_usb_checks_wrong_marker_device_mount_and_ancestry(self):
        variants = [("marker", b"f"*32+b"\n"), ("marker", F.USB_TRIAL.encode()),
                    ("mounts", f"{DEVICE} {MOUNT} tmpfs rw 0 0\n".encode()),
                    ("mounts", f"/dev/sdb1 {MOUNT} vfat rw 0 0\n".encode()),
                    ("mounts", f"{DEVICE} {MOUNT} vfat rw 0 0\nnone {MOUNT}/x tmpfs rw 0 0\n".encode()),
                    ("subsystem", b"/sys/bus/pci\n"), ("vendor", b"bad\n"),
                    ("block", b"/sys/devices/platform/not-usb/block/sda/sda1\n")]
        for occurrence in (0, 1):
            for label, raw in variants:
                with self.subTest(occurrence=occurrence, label=label), tempfile.TemporaryDirectory() as d:
                    self.root = Path(d); self.reader = FakeReader()
                    self.reader.overrides[(label, occurrence)] = raw
                    self.reject()

    def test_usb_mount_options_or_vendor_change_refuse_success(self):
        for label, raw in (("vendor", b"4321\n"),
                ("mounts", f"{DEVICE} {MOUNT} vfat ro,nosuid 0 0\n".encode())):
            with self.subTest(label=label), tempfile.TemporaryDirectory() as d:
                self.root = Path(d); self.reader = FakeReader()
                self.reader.overrides[(label, 1)] = raw
                self.reject()

    def test_status_bit_and_unrelated_mount_changes_allowed(self):
        self.reader.fixture.capture["registers_after"]["0xf0021100"] ^= 1 << 24
        self.reader.overrides[("mounts", 1)] = f"{DEVICE} {MOUNT} vfat nosuid,rw 0 0\nnone /else tmpfs rw 0 0\n".encode()
        self.collect()

    def test_every_transport_failure_stops_without_retry(self):
        for step in range(38):
            with self.subTest(step=step), tempfile.TemporaryDirectory() as d:
                self.root = Path(d); self.reader = FakeReader(); self.reader.fail_at = step
                self.reject(TimeoutError)
                self.assertEqual(len(self.reader.calls), step+1)

    def test_short_or_oversized_binary_reads_refused(self):
        for label, raw in (("metadata", bytes(639)), ("metadata", bytes(641)),
                           ("table", bytes(5759)), ("table", bytes(5761))):
            with self.subTest(label=label, size=len(raw)), tempfile.TemporaryDirectory() as d:
                self.root = Path(d); self.reader = FakeReader()
                self.reader.overrides[(label, 0)] = raw
                self.reject()

    def test_reader_hashes_rechecked_and_final_module_snapshot_is_last(self):
        for role in READERS:
            for occurrence in (0, 1):
                with self.subTest(role=role, occurrence=occurrence), tempfile.TemporaryDirectory() as d:
                    self.root = Path(d); self.reader = FakeReader()
                    self.reader.overrides[("hash_" + role, occurrence)] = b"0"*64+b"  /tmp/wrong\n"
                    self.reject()

    def test_invalid_identity_paths_and_existing_output_make_no_reads(self):
        for change in ({"expected_boot_id": "bad"}, {"expected_usb_trial": "bad"},
                       {"usb_mount": "/tmp/mnt/usb/a/../b"}, {"usb_device": "/dev/sda;bad"},
                       {"metadata_reader": {"path": "/tmp/a$(bad)", "digest": "1"*64}}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.collect(**change)
            self.assertEqual(self.reader.calls, [])
        (self.root / "capture").mkdir()
        with self.assertRaises(FileExistsError):
            self.collect()
        self.assertEqual(self.reader.calls, [])

    def test_deadline_and_publication_failures_retain_partial_evidence(self):
        ticks = iter([100, 100, 161])
        self.reject(monotonic=lambda: next(ticks))
        with tempfile.TemporaryDirectory() as d:
            self.root = Path(d); self.reader = FakeReader()
            with mock.patch.object(C.os, "link", side_effect=OSError("Synthetic publication failure")):
                self.reject(OSError)
            self.assertTrue((self.root / "capture/osd_table_after.bin").exists())

    def test_artifacts_join_existing_assembler_without_promoting_readiness(self):
        f = self.reader.fixture; report = self.collect()
        f.capture.update(kind="rehearsal", registers_before=report["registers_before"],
                         registers_after=report["registers_after"],
                         captured_at=report["captured_at"], expires_at=report["expires_at"])
        for name, row in report["artifacts"].items():
            f.put(name, (self.root / "capture" / row["path"]).read_bytes(), captured=True)
        with mock.patch.object(C.A, "EXPECTED_MODULE_SHA256", F.sha(f.blobs["module"])):
            _, package = C.A.assemble_bytes(f.build, f.capture, f.blobs,
                expected_run=F.RUN, expected_boot_id=F.BOOT, expected_tag=F.TAG, now=F.NOW, rehearsal=True)
        self.assertFalse(package["launch_ready"])
        self.assertFalse(package["protected_inventory_complete"])

    def test_active_surface_and_table_crossing_section_boundary(self):
        f = self.reader.fixture; virtual = 0xd20ff000; physical = virtual - 0xc0000000
        bitmap = 0x471f5000
        meta = bytearray(f.blobs["osd_metadata_before"])
        struct.pack_into("<I", meta, 0x268, virtual)
        struct.pack_into("<I", meta, 0x1ac+24, 0)
        table = bytearray(f.blobs["osd_table_before"])
        struct.pack_into("<12I", table, 0, 0xe0000000, 0x40000000 | (bitmap >> 4),
                         0xe4ff01e0, 0, 0, 0x10001000, 0, 0, 0, 0x04380780, 0x438, 0x780)
        for phase in ("before", "after"):
            f.put("osd_metadata_" + phase, meta, captured=True)
            f.put("osd_table_" + phase, table, captured=True)
            f.capture["registers_" + phase].update({"0x7484": 0x12100002,
                "0xf0021100": 0x0020c001, "0xf0021114": physical >> 4, "0xf0021124": bitmap >> 4})
        result = self.collect()
        self.assertEqual(result["table_physical"], physical)
        self.assertEqual(result["derived_display_spans"][1]["start"], bitmap)
        self.assertEqual(result["registers_before"]["0x7484"], 0x12100002)
        with tempfile.TemporaryDirectory() as d:
            self.root = Path(d); self.reader = FakeReader(f)
            for phase in ("before", "after"):
                f.capture["registers_" + phase]["0xf0021124"] += 1
            self.reject()

    def test_cli_uses_injected_rehearsal_without_ssh(self):
        module = self.root / "synthetic.ko"; data = synthetic_module(); module.write_bytes(data)
        args = ["--host", "tv.invalid", "--identity", "unused", "--known-hosts", "unused",
                "--factory-module", str(module), "--boot-id", F.BOOT, "--usb-trial", F.USB_TRIAL,
                "--usb-mount", MOUNT, "--usb-device", DEVICE, "--output", str(self.root / "capture")]
        for option, role in (("metadata-reader", "metadata"), ("register-reader", "registers")):
            args += ["--" + option, READERS[role]["path"], "--" + option + "-sha256", READERS[role]["digest"]]
        with mock.patch.object(C, "FACTORY_SHA256", C.R.sha(data)), \
                mock.patch.object(C.R, "SSHReader", return_value=self.reader), \
                mock.patch.object(C.R, "bounded_process", side_effect=AssertionError("No SSH")), \
                mock.patch("builtins.print") as output:
            C.main(args)
        result = json.loads(output.call_args.args[0])
        self.assertEqual(result["kind"], "rehearsal")
        self.assertFalse(result["launch_ready"])


if __name__ == "__main__":
    unittest.main()
