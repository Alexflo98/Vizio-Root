#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check CPU-map setup in one owner-supplied prepared MG186 APROC payload.

Executes bounded ARM/Thumb fragments in Unicorn with CP15 effects modeled.
No device access, physical boot, SoC bus model or vendor payload is supplied.
See docs/mg186-aproc-stop-protocol.md for exact scope and prerequisites.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys
import unicorn
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_WRITE
from unicorn.arm_const import (
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
    UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
    UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
    UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
    UC_ARM_REG_CPSR,
)

EXPECTED_BYTES = 578048
EXPECTED_SHA256 = "b8d34df5271e52eb534ede4355a61ca41b2fa17ea837a3fe0805e5dfcfe8b598"
REGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
        UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
        UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
        UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC]
TABLE = 0x928000

class Machine:
    def __init__(self, data, control=0x00050078, domain=0x55555556):
        self.u = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        self.u.mem_map(0, 0x2000000)
        self.u.mem_write(0, data)
        self.u.reg_write(UC_ARM_REG_CPSR, 0xd3)
        self.u.reg_write(UC_ARM_REG_SP, 0x700000)
        self.u.reg_write(UC_ARM_REG_LR, 0x7f0000)
        self.cp = {(1,0,0,0):control, (3,0,0,0):domain}
        self.cp_trace = []
        self.writes = []
        self.instructions = 0
        self.pcs = set()
        self.u.hook_add(UC_HOOK_CODE, self.code)
        self.u.hook_add(UC_HOOK_MEM_WRITE, self.write)
    def code(self, u, address, size, _):
        self.instructions += 1
        self.pcs.add(address)
        if size != 4 or u.reg_read(UC_ARM_REG_CPSR) & 0x20:
            return  # This proof only models the reached ARM CP15 instructions.
        word = struct.unpack('<I', u.mem_read(address, 4))[0]
        if word & 0x0f000f10 != 0x0e000f10:
            return
        # All reached CP15 instructions in this fragment are unconditional.
        assert word >> 28 == 14
        key = ((word >> 16)&15, word&15, (word>>5)&7, (word>>21)&7)
        reg = REGS[(word>>12)&15]
        read = bool(word & (1<<20))
        if read:
            assert key in self.cp, key
            value = self.cp[key]
            u.reg_write(reg, value)
        else:
            value = u.reg_read(reg)
            self.cp[key] = value
        self.cp_trace.append(dict(pc=hex(address), instruction=hex(word),
            operation='read' if read else 'write', key=key, value=hex(value)))
        # Do not enable Unicorn's MMU/caches or pretend to model SoC routing.
        u.reg_write(UC_ARM_REG_PC, address+4)
    def write(self, u, access, address, size, value, _):
        assert address < 0x2000000, hex(address)
        self.writes.append((address,size,value))
    def run(self, start, end=0x7f0000, limit=100000):
        self.u.emu_start(start,end,count=limit)
        assert self.u.reg_read(UC_ARM_REG_PC)==end, hex(self.u.reg_read(UC_ARM_REG_PC))

def expected_table():
    result=[(i<<20)|0x12 for i in range(4096)]
    for i in range(32):
        result[i]=(i<<20)|0xc1e
        result[0x800+i]=((0x800+i)<<20)|0xc16
    for i in (0xf00,0xf20,0xfff):result[i]=(i<<20)|0xc12
    return result

def check(data):
    if not __debug__:
        raise ValueError("Assertions are required for this verifier")
    if len(data) != EXPECTED_BYTES or hashlib.sha256(data).hexdigest() != EXPECTED_SHA256:
        raise ValueError("Unsupported prepared payload")
    cases=[]
    # Execute main's actual initial BL and all CPU-setup calls through 3b0c.
    for initial_control, initial_domain in [(0x50078,0x55555556),(0,0),(0x00c5107d,0xffffffff)]:
        m=Machine(data,initial_control,initial_domain)
        m.u.mem_write(TABLE-16,b'Z'*16+b'\xa5'*0x4000+b'Z'*16)
        m.run(0x25c48,end=0x3b10)
        descriptors=list(struct.unpack('<4096I',m.u.mem_read(TABLE,0x4000)))
        assert descriptors==expected_table()
        assert m.u.mem_read(TABLE-16,16)==b'Z'*16
        assert m.u.mem_read(TABLE+0x4000,16)==b'Z'*16
        assert m.cp[(15,2,4,0)]==0xf000000b
        assert m.cp[(2,0,0,0)]==TABLE
        assert m.cp[(3,0,0,0)]==(initial_domain&~3)|1
        assert m.cp[(1,0,0,0)]==initial_control|0x1805
        assert {0x3aec,0x49bc,0x486c,0x46c4}<=m.pcs
        assert len([w for w in m.writes if TABLE<=w[0]<TABLE+0x4000])==4163
        assert all(TABLE<=a and a+n<=TABLE+0x4000 or 0x6ff000<=a and a+n<=0x700000
                   for a,n,value in m.writes)
        cases.append(dict(name='actual-main-prefix',initial_control=hex(initial_control),
            initial_domain=hex(initial_domain),instructions=m.instructions,
            table_entries_compared=4096,table_writes=4163,cp15=m.cp_trace,
            memory_writes_outside_table='Only stack pushes; no MMIO',
            table_sha256=hashlib.sha256(m.u.mem_read(TABLE,0x4000)).hexdigest()))

    # Extend one execution to reset/runtime entry, including actual ARM/Thumb C
    # runtime setup. Stop before platform MMIO and scheduler initialization.
    m=Machine(data)
    m.run(0,end=0x3b10)
    assert list(struct.unpack('<4096I',m.u.mem_read(TABLE,0x4000)))==expected_table()
    assert {0x6b2ec,0x54,0x208,0x25c48,0x3aec,0x49bc,0x486c}<=m.pcs
    assert m.cp[(15,2,4,0)]==0xf000000b and m.cp[(2,0,0,0)]==TABLE
    assert all(address<0x2000000 for address,size,value in m.writes)
    cases.append(dict(name='reset-through-runtime-and-CPU-setup',instructions=m.instructions,
        table_entries_compared=4096,cp15=m.cp_trace,
        note='Actual runtime initialization and stack/RAM writes; no platform MMIO or full firmware boot'))

    # The table builder rejects any of its 14 low address bits before CP15/write.
    for bit in range(14):
        m=Machine(data);m.u.reg_write(UC_ARM_REG_R0,TABLE|(1<<bit));m.run(0x486c)
        assert m.u.reg_read(UC_ARM_REG_R0)==0 and not m.writes and not m.cp_trace
        cases.append(dict(name='unaligned-table-refused',bit=bit,instructions=m.instructions,
            memory_writes=0,cp15_accesses=0))

    # Check the exact peripheral-port encoding helper, not the hardware meaning.
    for base,size in [(0xf0000000,11),(0xf0000fff,0xffffffff),(0x12345000,3),(0,0)]:
        m=Machine(data);m.u.reg_write(UC_ARM_REG_R0,base);m.u.reg_write(UC_ARM_REG_R1,size)
        m.run(0x49bc)
        assert m.cp[(15,2,4,0)]==(base&~0xfff)|(size&31)
        assert not m.writes and len(m.cp_trace)==1
        cases.append(dict(name='peripheral-port-encoding',base=hex(base),size=size,
            cp15=m.cp_trace,invalid_size_not_validated_by_factory=True))

    descriptors=expected_table()
    samples=[]
    for va in [0,0x41000,0x493400,0x928000,0x1ffffff,0x2000000,
               0x80493400,0x81ffffff,0x82000000,0xf0000c00,0xf0000e00,
               0xf0001000,0xf0008030,0xf0008900,0xf2000730,0xffff0000]:
        desc=descriptors[va>>20]
        samples.append(dict(APROC_VA=hex(va),descriptor=hex(desc),
            section_address_bits=hex((desc&0xfff00000)|(va&0xfffff)),
            caveat='APROC physical section address only; access attributes and SoC/host routing are separate'))
    proof=dict(status='PASS',cases=len(cases),payload_sha256=hashlib.sha256(data).hexdigest(),
        script_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        hardware_access=False,full_firmware_boot=False,
        modeled=['CP15 reads/writes and all cache/TLB effects','initial control/domain values','RAM placement and stack'],
        actual=['Main prefix and CPU-setup control flow','table stores and all4096descriptor values',
            'CP15 operation operands','invalid-table refusal and port encoding'],
        TTBR=hex(TABLE),table_sha256=cases[0]['table_sha256'],samples=samples,details=cases,
        conclusion='APROC section address bits remain identity for the inspected port banks; c15 port selection and SoC interconnect are not host address translation proof')
    return proof

def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--payload", type=Path, required=True,
                        help="Matching prepared payload, not the firmware container")
    parser.add_argument("--output", type=Path, required=True,
                        help="New JSON proof path; parent must exist, never overwritten")
    args = parser.parse_args(argv)
    if not __debug__:
        parser.error("Assertions are required; run without -O or PYTHONOPTIMIZE")
    if args.output.exists() or args.output.is_symlink():
        parser.error("Output already exists; choose a new proof path")
    if not args.payload.is_file() or args.payload.stat().st_size != EXPECTED_BYTES:
        parser.error("Expected a regular 578048-byte prepared payload")
    with args.payload.open("rb") as source:
        data = source.read(EXPECTED_BYTES + 1)
    if len(data) != EXPECTED_BYTES or hashlib.sha256(data).hexdigest() != EXPECTED_SHA256:
        parser.error("Payload hash mismatch; unsupported firmware is not executed")
    result = check(data)
    result["python_version"] = sys.version.split()[0]
    result["unicorn_version"] = unicorn.__version__
    # Exclusive creation also catches a file created after the initial check.
    with args.output.open("x", encoding="utf-8") as target:
        json.dump(result, target, indent=2)
        target.write("\n")
    print(f"PASS: {result['cases']} firmware CPU-map cases; no TV access; {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
