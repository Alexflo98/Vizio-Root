#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Observe MG186 display, memory and USB context; no writes or kernel launch.

Uses the exact owner-supplied factory module to compare selected relocated
getter instructions. Reader executables must already be installed and reviewed.
Matching observations do not establish exclusive ownership or launch readiness.
"""
import argparse
import math
import os
from pathlib import Path, PurePosixPath
import re
import struct
import subprocess
import sys
import time

import collect_ram_log as R
import assemble_mute as A

ELF = A.load_helper("context_factory_elf", "tools/owner-modules/arm_veneers.py")
FACTORY_SHA256 = "6b957cdc00c1830879b99fbafc554e2cd4b91bf756759d0d7f9b3532fff12047"
METADATA_OFFSET, METADATA_BYTES, TABLE_BYTES = 0xcde40, 0x280, 120 * 48
MEMORY_PATH = "/sys/firmware/devicetree/base/memory@0/reg"
MODULE_STATE = "/sys/module/mtk_mod/initstate"
MODULE_PATHS = [R.BOOT, MODULE_STATE, "/sys/module/mtk_mod/sections/.text",
                "/sys/module/mtk_mod/sections/.bss", R.BOOT, MODULE_STATE]
GETTERS = ("_OSD_PLA_Get_Hw_RealBmpAddr", "OSD_PLA_GetFirstRegion",
           "_OSD_RGN_GetDataAddr", "_OSD_RGN_GetDecEn", "_OSD_RGN_GetDecMode",
           "_OSD_RGN_GetASel", "_OSD_RGN_GetYrSel", "_OSD_RGN_GetUgSel",
           "_OSD_RGN_GetVbSel", "_OSD_RGN_GetHMirror", "_OSD_RGN_GetVFlip",
           "_OSD_PLA_GetHdrIrqStatus")
require = R.require


class FactoryLayout:
    def __init__(self, data):
        require(type(data) is bytes and R.sha(data) == FACTORY_SHA256, "Wrong factory module bytes")
        payload, _ = ELF.unsigned_payload(data, explicitly_strip=True)
        self.elf = ELF.Elf(payload)  # Parse a local copy; never transform or deploy it.
        self.digest = R.sha(data)
        self.sizes = {name: self.elf.headers[self.elf.byname[name]][5] for name in (".text", ".bss")}
        require(METADATA_OFFSET + METADATA_BYTES <= self.sizes[".bss"], "Metadata outside factory BSS")
        self.functions = []
        for name in GETTERS:
            symbols = [s for i, s in enumerate(self.elf.symbols) if self.elf.symbol_name(i) == name]
            require(len(symbols) == 1, "Missing/duplicate getter " + name)
            symbol = symbols[0]
            _, offset, size, info, _, section = symbol
            require(info & 15 == 2 and section == self.elf.byname[".text"] and
                    offset % 4 == 0 and 0 < size <= 4096 and size % 4 == 0 and
                    offset + size <= self.sizes[".text"], "Unsupported getter layout")
            self.functions.append((name, offset, size, section))

    def sections(self, raw, boot):
        lines = raw.decode("ascii").splitlines(keepends=True)
        require(len(lines) == 6 and lines[0] == lines[4] == boot + "\n" and
                lines[1] == lines[5] == "live\n", "Boot or stock module state changed")
        result = {}
        for name, line in zip((".text", ".bss"), lines[2:4]):
            require(re.fullmatch(r"(?:0x)?[0-9a-fA-F]{8}\n", line), "Invalid stock section address")
            address = int(line, 16)
            require(address % 4 == 0 and 0xb0000000 <= address and
                    address + self.sizes[name] <= 0xc0000000, "Unsupported stock section extent")
            result[name] = address
        require(result[".text"] + self.sizes[".text"] <= result[".bss"], "Overlapping stock sections")
        return result

    def getters(self, sections):
        e = self.elf
        for name, offset, size, section in self.functions:
            code = bytearray(e.parts[section][offset:offset + size])
            touched = set()
            for index, header in enumerate(e.headers):
                if header[1] != 9 or header[7] != section:
                    continue
                for at, info in ELF.REL.iter_unpack(e.parts[index]):
                    if not offset <= at < offset + size:
                        continue
                    require(info & 255 == 2 and at % 4 == 0 and at + 4 <= offset + size
                            and at not in touched, "Unsupported getter relocation")
                    touched.add(at)
                    symbol = e.symbols[info >> 8]
                    require(symbol[5] < len(e.names) and e.names[symbol[5]] in sections,
                            "Getter relocation needs an unsupported section")
                    target = e.names[symbol[5]]
                    require(symbol[1] < self.sizes[target], "Getter relocation target outside section")
                    addend = struct.unpack_from("<I", code, at - offset)[0]
                    value = sections[target] + symbol[1] + addend
                    require(value <= 0xffffffff, "Getter relocation overflow")
                    struct.pack_into("<I", code, at - offset, value)
            yield name, sections[".text"] + offset, bytes(code)


def parse_registers(raw, addresses):
    lines = raw.decode("ascii").splitlines(keepends=True)
    require(len(lines) == len(addresses), "Missing/extra register lines")
    result = {}
    for line in lines:
        match = re.fullmatch(r"((?:0x)?[0-9a-fA-F]{1,8})[ \t]+((?:0x)?[0-9a-fA-F]{1,8})\n", line)
        require(match is not None, "Malformed register line")
        address, value = (int(x, 16) for x in match.groups())
        require(address in addresses and hex(address) not in result, "Unexpected/duplicate register address")
        result[hex(address)] = value
    return result


def usb_spec(mount, device):
    require(type(mount) is str and re.fullmatch(r"/tmp/mnt/usb/[A-Za-z0-9_-]{1,64}", mount),
            "Unsupported USB mount path")
    require(type(device) is str and re.fullmatch(r"/dev/sd[a-z]{1,2}[1-9][0-9]{0,2}", device),
            "Expected an explicit USB block partition")
    return {"mount": mount, "device": device, "marker": mount + "/MG186.ID"}


def selected_mount(raw, usb):
    rows = [line.split() for line in raw.decode("ascii").splitlines()]
    require(all(len(row) == 6 for row in rows), "Malformed mount table")
    selected = [row for row in rows if row[1] == usb["mount"]]
    require(len(selected) == 1 and selected[0][0] == usb["device"] and selected[0][2] == "vfat",
            "USB mount/device/filesystem mismatch")
    require(not any(row[1].startswith(usb["mount"] + "/") for row in rows), "Nested USB mount")
    row = selected[0]
    return [*row[:3], sorted(row[3].split(",")), *row[4:]]


def usb_parent(raw):
    require(type(raw) is bytes and len(raw) <= 1024, "Invalid block sysfs path")
    path = raw.decode("ascii")
    require(re.fullmatch(r"/sys/devices/[A-Za-z0-9_./:-]+\n", path), "Invalid block sysfs path")
    path = path[:-1]
    require(str(PurePosixPath(path)) == path and ".." not in PurePosixPath(path).parts,
            "Noncanonical block sysfs path")
    for parent in PurePosixPath(path).parents:
        if re.fullmatch(r"[0-9]+-[0-9]+(?:\.[0-9]+)*", parent.name):
            return str(parent)
    raise ValueError("No supported USB-device ancestor")


def collect(transport, output, *, factory, expected_boot_id, expected_usb_trial,
            metadata_reader, register_reader, usb_mount, usb_device,
            wall=time.time, monotonic=time.monotonic):
    require(type(expected_boot_id) is str and re.fullmatch(
        r"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}", expected_boot_id), "Invalid boot ID")
    require(type(expected_usb_trial) is str and re.fullmatch(r"[0-9a-f]{32}", expected_usb_trial),
            "Invalid USB marker identity")
    require(isinstance(factory, FactoryLayout), "Missing reviewed factory layout")
    readers = {"metadata": R.reader_spec(**metadata_reader), "registers": R.reader_spec(**register_reader)}
    require(readers["metadata"]["path"] != readers["registers"]["path"], "Reader paths must differ")
    usb = usb_spec(usb_mount, usb_device)
    kind = transport.kind
    require(kind in ("captured", "rehearsal"), "Unspecified capture provenance")
    started_wall, started = wall(), monotonic()
    require(math.isfinite(started_wall) and started_wall >= 0 and math.isfinite(started), "Invalid clock")
    output = Path(output); output.mkdir(mode=0o700)
    operations, files, blobs = [], {}, {}

    def invoke(label, argv, limit):
        remaining = R.MAX_SECONDS - (monotonic() - started)
        require(remaining > 0, "Capture deadline expired")
        data = transport.run(argv, max_bytes=limit, timeout=min(10, remaining))
        require(type(data) is bytes and len(data) <= limit, "Invalid transport output")
        require(0 <= monotonic() - started < R.MAX_SECONDS, "Capture deadline expired")
        filename = label + ".bin"; R.write_new(output / filename, data)
        record = {"path": filename, "bytes": len(data), "sha256": R.sha(data)}
        files[label] = record; blobs[label] = data
        operations.append({"operation": label, "argv": argv, **record})
        return data

    def read_file(label, path, limit):
        return invoke(label, ["cat", path], limit)

    def check_readers(phase):
        for role, spec in readers.items():
            data = invoke("reader_" + role + "_" + phase, ["sha256sum", spec["path"]], 512)
            require(data == (spec["sha256"] + "  " + spec["path"] + "\n").encode(),
                    "Reader file hash mismatch: " + role)

    def read_virtual(label, address, size):
        data = invoke(label, [readers["metadata"]["path"], hex(address), str(size)], size)
        require(len(data) == size, "Incomplete virtual-memory read")
        return data

    def registers(label, addresses):
        return parse_registers(invoke(label, [readers["registers"]["path"]] +
                                      [hex(a) for a in addresses], len(addresses) * 40), addresses)

    def usb_snapshot(phase):
        mount = selected_mount(read_file("mounts_" + phase, "/proc/mounts", 131072), usb)
        block = invoke("usb_block_" + phase,
                       ["readlink", "-f", "/sys/class/block/" + usb["device"].split("/")[-1]], 1024)
        parent = usb_parent(block)
        subsystem = invoke("usb_subsystem_" + phase, ["readlink", "-f", parent + "/subsystem"], 256)
        require(subsystem == b"/sys/bus/usb\n", "Block ancestor is not a USB device")
        vendor = read_file("usb_vendor_" + phase, parent + "/idVendor", 5)
        require(re.fullmatch(b"[0-9a-fA-F]{4}\n", vendor), "Invalid USB vendor attribute")
        marker = read_file("usb_marker_" + phase, usb["marker"], 33)
        require(marker == expected_usb_trial.encode() + b"\n", "Wrong USB marker bytes")
        return {"mount": mount, "block_path": block.decode().rstrip("\n"),
                "usb_parent": parent, "vendor": vendor.decode().rstrip("\n")}

    def display_snapshot(phase, sections, memory):
        meta = read_virtual("osd_metadata_" + phase, sections[".bss"] + METADATA_OFFSET, METADATA_BYTES)
        if phase == "after":
            require(meta == blobs["osd_metadata_before"], "OSD metadata changed")
        require(A.word(meta, 0) == 0xf0068300 and
                [A.word(meta, 8 + 4*i) for i in range(5)] == list(A.PLANES), "Wrong OSD metadata layout")
        va = A.word(meta, 0x268)
        require(0xd0000000 <= va <= 0xdeffe000 and va % 16 == 0, "Unsupported OSD table pointer")
        physical, page = va - 0xc0000000, (va - 0xc0000000) & ~4095
        require(physical + TABLE_BYTES <= page + 8192 and A.contains(memory, (page, page + 8192)),
                "Table extent outside captured RAM")
        # Verify translation entries before following the table pointer or reading MMIO.
        sections_used = range(va >> 20, (va + TABLE_BYTES - 1 >> 20) + 1)
        mapping = registers("pgd_" + phase, [0x7c00] + [0x4000 + 4*s for s in sections_used])
        require(mapping["0x7c00"] & 0xfff00003 == 0xf0000002, "Wrong MMIO section mapping")
        for s in sections_used:
            require(mapping[hex(0x4000 + 4*s)] & 0xfff00003 == ((s << 20) - 0xc0000000) | 2,
                    "Table section mapping mismatch")
        mapping.update(registers("osd_registers_" + phase, [0xf0068308, 0xf006830c] +
                                 [a + off for a in A.PLANES for off in (0, 0x14, 0x24)]))
        require(mapping["0xf0068308"] & 0x00010001 == 0 and mapping["0xf006830c"] & 1 == 0,
                "OSD address translation is enabled")
        read_virtual("osd_table_" + phase, va, TABLE_BYTES)
        return mapping

    try:
        check_readers("before")
        state = invoke("module_before", ["cat", *MODULE_PATHS], 512)
        sections = factory.sections(state, expected_boot_id)
        # Selected live getters must match before their metadata layout is used.
        for name, address, expected in factory.getters(sections):
            require(read_virtual("getter_" + name, address, len(expected)) == expected,
                    "Live factory getter differs: " + name)
        memory_raw = read_file("memory_reg", MEMORY_PATH, 128)
        memory = A.memory_ranges(memory_raw)
        usb_before = usb_snapshot("before")
        before = display_snapshot("before", sections, memory)
        after = display_snapshot("after", sections, memory)
        table, protected = A.captured_osd({"registers_before": before, "registers_after": after}, blobs, memory)
        require(read_file("memory_reg_after", MEMORY_PATH, 128) == memory_raw, "Memory map changed")
        usb_after = usb_snapshot("after")
        require(usb_before == usb_after, "USB mount or device changed")
        check_readers("after")
        state_after = invoke("module_after", ["cat", *MODULE_PATHS], 512)
        require(factory.sections(state_after, expected_boot_id) == sections, "Stock module sections changed")
        finished, elapsed = wall(), monotonic() - started
        require(math.isfinite(finished) and 0 <= elapsed < R.MAX_SECONDS and
                started_wall <= finished <= int(started_wall) + R.MAX_SECONDS and
                abs(finished - started_wall - elapsed) <= 2, "Capture clock changed or deadline expired")
        artifacts = {name: files[name] for name in ("memory_reg", "osd_metadata_before", "osd_metadata_after",
                                                   "osd_table_before", "osd_table_after")}
        artifacts["usb_marker"] = files["usb_marker_before"]
        report = {"schema": "mg186-tv-context-observation-v1", "kind": kind,
                  "boot_id": expected_boot_id, "usb_trial": expected_usb_trial,
                  "captured_at": int(started_wall), "finished_at": finished,
                  "expires_at": int(started_wall) + R.MAX_SECONDS, "elapsed_seconds": elapsed,
                  "factory_module_sha256": factory.digest, "selected_live_getters_matched": len(GETTERS),
                  "module_sections": sections, "metadata_address": sections[".bss"] + METADATA_OFFSET,
                  "readers": readers, "usb": usb_before, "registers_before": before,
                  "registers_after": after, "table_physical": table, "derived_display_spans": protected,
                  "files": files, "operations": operations, "artifacts": artifacts,
                  "launch_ready": False, "protected_inventory_complete": False,
                  "layout_and_exclusive_lifetime_verified": False, "USB_write_verified": False,
                  "limits": ["Selected getters and repeated snapshots do not establish exclusive lifetime",
                             "USB ancestry and marker do not establish uniqueness, writeability or recovery",
                             "Reader binaries require independent review; file hashes do not prevent replacement",
                             "Logger/session binding, supplemental ownership and launch/recovery remain separate"]}
        R.write_new(output / ".observation.pending", R.json_bytes(report))
        os.link(output / ".observation.pending", output / "observation.json")
        return report
    except Exception as error:
        R.write_new(output / "failure.json", R.json_bytes({"status": "FAILED", "kind": kind,
                    "error": str(error), "operations": operations, "launch_ready": False}))
        raise


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("host", "identity", "known-hosts", "factory-module", "boot-id", "usb-trial",
                 "metadata-reader", "metadata-reader-sha256", "register-reader", "register-reader-sha256",
                 "usb-mount", "usb-device", "output"):
        parser.add_argument("--" + name, required=True)
    args = parser.parse_args(argv)
    factory = FactoryLayout(A.read_regular(Path(args.factory_module)))
    report = collect(R.SSHReader(args.host, args.identity, args.known_hosts), args.output, factory=factory,
        expected_boot_id=args.boot_id, expected_usb_trial=args.usb_trial,
        metadata_reader={"path": args.metadata_reader, "digest": args.metadata_reader_sha256},
        register_reader={"path": args.register_reader, "digest": args.register_reader_sha256},
        usb_mount=args.usb_mount, usb_device=args.usb_device)
    print(R.json_bytes({"output": str(Path(args.output).resolve()), "kind": report["kind"],
                       "launch_ready": False}).decode().strip())


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, TimeoutError, subprocess.SubprocessError) as error:
        sys.exit("Context collection failed: " + str(error))
