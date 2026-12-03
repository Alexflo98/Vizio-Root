"""Extend a freshly bound diagnostic image with this boot's OSD reservation.

Run after the existing rebind-relocated-kernel.py, before stage/capture. Fail
closed if the metadata and allocated RAM logger belong to different boots.
No TV access or writes are performed by this image assembly step.
"""
from pathlib import Path
import ctypes as C
import hashlib
import json
import struct

root = Path(__file__).resolve().parents[2]
b = root / "private/handoff-2026-11-28"
d = root / "private/display-2026-11-28"
m = json.loads((b / "bootlog-image.json").read_text())
regions = json.loads((d / "active-regions.json").read_text())
assert m["buffer"]["boot_id"] == regions["boot_id"]
table = int(regions["region_table_va"], 16) - 0xc0000000
page = table & ~4095
assert 0x10000000 <= table <= 0x26ffe000 and table % 16 == 0
assert table - page + 120 * 48 <= 8192
log = int(m["buffer"]["physical"], 16)
assert page + 8192 <= log or log + 65536 <= page

for r in regions["regions"]:
    desc = struct.unpack("<12I", bytes.fromhex(r["descriptor_hex"]))
    assert desc[0] == 0xe0000000 and desc[2] == 0xe4ff01e0 and desc[3] == 0
    assert desc[5] == 0x10001000 and desc[9:] == (0x04380780, 0x438, 0x780)
    assert r["width"] == 1920 and r["height"] == 1080 and r["stride"] == 7680
    assert r["bitmap"] == r["hw_bitmap"]
assert [r["plane"] for r in regions["regions"]] == [0, 1, 2]

image = Path(m["image"])
raw = image.read_bytes()
assert hashlib.sha256(raw).hexdigest() == m["sha256"]
kernel = (b / "zImage-bootlog-final").read_bytes()
assert raw.startswith(kernel)
old = raw[len(kernel):]
assert old[:4] == b"\xd0\x0d\xfe\xed"
lib = C.CDLL(str(b / "libfdt.dylib"))
lib.fdt_add_mem_rsv.argtypes = [C.c_void_p, C.c_uint64, C.c_uint64]
lib.fdt_get_mem_rsv.argtypes = [C.c_void_p, C.c_int,
                              C.POINTER(C.c_uint64), C.POINTER(C.c_uint64)]
lib.fdt_getprop.restype = C.c_void_p
buf = C.create_string_buffer(16384)
assert lib.fdt_open_into(C.create_string_buffer(old), buf, len(buf)) == 0
assert lib.fdt_add_mem_rsv(buf, page, 8192) == 0
node = lib.fdt_path_offset(buf, b"/chosen")
assert node >= 0


def setprop(name, value):
    assert lib.fdt_setprop(buf, node, name, C.create_string_buffer(value), len(value)) == 0


args = m["bootargs"] + " clk_ignore_unused"
assert len(args.encode()) < 1024
setprop(b"bootargs", args.encode() + b"\0")
setprop(b"owner,display-test", b"")
setprop(b"owner,osd-table", struct.pack(">I", table))
assert lib.fdt_pack(buf) == 0
size = struct.unpack_from(">I", buf.raw, 4)[0]
dtb = buf.raw[:size]
reserved = []
for i in range(lib.fdt_num_mem_rsv(buf)):
    a, n = C.c_uint64(), C.c_uint64()
    assert lib.fdt_get_mem_rsv(buf, i, C.byref(a), C.byref(n)) == 0
    reserved.append((a.value, n.value))
assert (page, 8192) in reserved
size_out = C.c_int()
memory_node = lib.fdt_path_offset(buf, b"/memory@0")
memory_ptr = lib.fdt_getprop(buf, memory_node, b"reg", C.byref(size_out))
assert C.string_at(memory_ptr, size_out.value).hex() == m["memory_reg_hex"]
result = kernel + dtb
image.write_bytes(result)
m.update(sha256=hashlib.sha256(result).hexdigest(), size=len(result), bootargs=args,
         display_table=hex(table), display_reserved=[hex(page), 8192],
         display_trial="v1")
(b / "bootlog-image.json").write_text(json.dumps(m, indent=2) + "\n")
(d / "display-image.json").write_text(json.dumps(m, indent=2) + "\n")
print(f"Display image {m['sha256']}; OSD table reserved at {page:#x}+8192")
