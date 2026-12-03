#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Execute four bounded mixer-consumer cases from a pinned MG186 payload.

Requires Python 3 and Unicorn. The caller supplies the exact prepared firmware;
no vendor payload or TV connection is included. Actual reset/post/consumer/copy
instructions run with synthetic PCM contents, host flag clears and cache models.
The result is conditional bank-order evidence, not live ownership, cache
visibility, scheduling, sound, or permission to attach to a running processor.
All behavioral checks use explicit exceptions and remain active under Python -O."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import stat
import struct

from unicorn import (
    Uc, UcError, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE,
    UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE,
)
from unicorn.arm_const import (
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
    UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
    UC_ARM_REG_CPSR, UC_ARM_REG_SPSR,
)

EXPECTED_BYTES = 578048
PIN = 'b8d34df5271e52eb534ede4355a61ca41b2fa17ea837a3fe0805e5dfcfe8b598'
D = 0x9d1d4 + 17 * 40
BASE = 0x6bc6f0
DEST = 0x600000
STACK = 0x7e0000
END = 0x7f0000
SHARED = 0x80493400
FLAG = SHARED + 4 * 0x7e0
BANK = SHARED + 4 * 0x7f0
CODE = (
    (0xd974, 0xd994),
    (0xace8, 0xad44),
    (0x3f08, 0x3f18),
    (0x64a3c, 0x64dc0),
    (0xb9b0, 0xc048),
    (0xa5dc, 0xa8ac),
    (0x455c, 0x459c),
    (0x475c, 0x4788),
    (0x3d8c, 0x3db0),
    (0x3ef0, 0x3ef8),
    (0x65970, 0x659a0),
    (0x3f1c, 0x3f3c),
    (0x3f84, 0x3fa4),
    (0x4650, 0x465c),
)

def req(x, s):
    if not x:
        raise RuntimeError(s)

def hx(v):
    return f'0x{v:08x}'

def merged(rows):
    out = []
    for (a, z) in sorted(rows):
        if out and a <= out[-1][1]:
            out[-1][1] = max(z, out[-1][1])
        else:
            out.append([a, z])
    return [[hx(a), hx(z)] for (a, z) in out]


class Machine:
    def __init__(self, b):
        self.b = b
        self.u = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        for (a, n) in [(0, 0x800000), (0x80493000, 0x4000), (0xf2000000, 0x1000)]:
            self.u.mem_map(a, n)
        self.u.mem_write(0, b)
        self.stage = 'reset'
        self.events = []
        self.pcs = set()
        self.n = 0
        self.sources = []
        self.cp = []
        self.u.hook_add(UC_HOOK_CODE, self.code)
        self.u.hook_add(UC_HOOK_MEM_WRITE, self.write)
        self.u.hook_add(UC_HOOK_MEM_READ, self.read)

    def put(self, a, v):
        self.u.mem_write(a, struct.pack('<I', v))

    def get(self, a):
        return struct.unpack('<I', self.u.mem_read(a, 4))[0]

    def code(self, u, a, s, _):
        req(any((x <= a < a + s <= z for (x, z) in CODE)), f'PC {a:x}')
        self.n += 1
        self.pcs.add(a)
        # Only these exact CP15 effects are substituted; all copy code executes.
        if a == 0x4560:
            req(self.get(a) == 0xee101f30, 'cachetype opcode')
            self.cp.append([hx(a), 'MRC cachetype modeled0x2000 (32-byte lines)'])
            u.reg_write(UC_ARM_REG_R1, 0x2000)
            u.reg_write(UC_ARM_REG_PC, a + 4)
        elif a in (0x476c, 0x4760, 0x4654):
            self.cp.append([hx(a), 'MCR cache operation/DSB effect modeled'])
            u.reg_write(UC_ARM_REG_PC, a + 4)
        elif a in (0x3ef0, 0x64ae0):
            self.events.append({
                'kind': 'copy-entry',
                'pc': hx(a),
                'step': self.n,
                'r0': hx(u.reg_read(UC_ARM_REG_R0)),
                'r1': hx(u.reg_read(UC_ARM_REG_R1)),
                'r2': hx(u.reg_read(UC_ARM_REG_R2)),
            })

    def read(self, u, t, a, s, v, _):
        if BASE <= a < BASE + 0x4800:
            self.sources.append((a, a + s))
        if a >= 0xf2000000:
            req(a == 0xf2000730 and s == 4, 'unexpected MMIO read')
            self.put(a, 0)

    def write(self, u, t, a, s, v, _):
        good = STACK - 256 <= a < a + s <= STACK or D <= a < a + s <= D + 40 or a in (FLAG, BANK, 0xf2000730, 0xf20007f0)
        good = good or (self.stage == 'reset' and BASE <= a < a + s <= BASE + 0x12000) or (self.stage == 'consume' and DEST <= a < a + s <= DEST + 0x1800)
        req(good, f'write {a:x}/{s} PC{u.reg_read(UC_ARM_REG_PC):x}')
        if D <= a < D + 40 or a in (FLAG, BANK):
            self.events.append({
                'kind': 'store',
                'pc': hx(u.reg_read(UC_ARM_REG_PC)),
                'step': self.n,
                'address': hx(a),
                'bytes': s,
                'value': v,
            })

    def run(self, pc, args=()):
        self.u.reg_write(UC_ARM_REG_CPSR, 0xd3)
        self.u.reg_write(UC_ARM_REG_SP, STACK)
        self.u.reg_write(UC_ARM_REG_LR, END)
        for (r, v) in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            self.u.reg_write(r, v)
        self.u.emu_start(pc, END, count=20000)
        req(self.u.reg_read(UC_ARM_REG_PC) == END, 'instruction bound')
        req(self.u.reg_read(UC_ARM_REG_SP) == STACK, 'SP')
        return self.u.reg_read(UC_ARM_REG_R0)

    def consume(self, name, posted=None):
        publication = []
        if posted is not None:
            # Synthetic host clear, then the actual command-6 bank-post callback.
            self.put(FLAG, 0)
            self.put(0x9dd9c + 12, posted)
            self.stage = 'post'
            self.events = []
            self.run(0xd974)
            publication = self.events[:]
        self.stage = 'consume'
        self.u.mem_write(DEST - 16, b'\xcc' * (0x1800 + 32))
        self.events = []
        self.sources = []
        self.cp = []
        self.pcs = set()
        self.n = 0
        before = [self.get(D + x) for x in (0x14, 0x18, 0x1c)]
        rc = self.run(0xb9b0, [11, DEST, 0xc00, 2])
        after = [self.get(D + x) for x in (0x14, 0x18, 0x1c)]
        req(bytes(self.u.mem_read(DEST - 16, 16)) == b'\xcc' * 16 and bytes(self.u.mem_read(DEST + 0x1800, 16)) == b'\xcc' * 16, 'destination bounds')
        if posted is None:
            req(rc == 2 and (not self.sources) and (not self.events) and (before == after == [0, 0, 0]), 'empty reset state')
            req(bytes(self.u.mem_read(DEST, 0x1800)) == b'\xcc' * 0x1800, 'unexpected empty copy')
        else:
            expect = [(BASE + posted * 0xc00, BASE + (posted + 1) * 0xc00), (BASE + 0x2400 + posted * 0xc00, BASE + 0x2400 + (posted + 1) * 0xc00)]
            req(rc == 0 and after == [posted] * 3, 'indices/result')
            req(merged(self.sources) == merged(expect), 'wrong source bank')
            for (plane, (a, z)) in enumerate(expect):
                req(bytes(self.u.mem_read(DEST + plane * 0xc00, 0xc00)) == bytes(self.u.mem_read(a, z - a)), 'copied content')
            req(self.get(FLAG) == 1 and self.get(BANK) == posted, 'wrong published bank')
            req(0x64ae0 in self.pcs and 0x65970 in self.pcs and (0xa5dc in self.pcs), 'actual copy/div/metadata missing')
            store14 = next((e['step'] for e in self.events if e.get('address') == hx(D + 0x14)))
            copies = [e['step'] for e in self.events if e['kind'] == 'copy-entry']
            store1c = next((e['step'] for e in self.events if e.get('address') == hx(D + 0x1c)))
            flag = next((e['step'] for e in self.events if e.get('address') == hx(FLAG)))
            bank = next((e['step'] for e in self.events if e.get('address') == hx(BANK)))
            req(store14 < min(copies) < max(copies) < store1c < flag < bank, 'order')
        return {
            'name': name,
            'instructions': self.n,
            'rc': rc,
            'actual_post_callback_stores': publication,
            'fields_14_18_1c_before': before,
            'fields_14_18_1c_after': after,
            'source_read_spans': merged(self.sources),
            'destination_sha256': hashlib.sha256(bytes(self.u.mem_read(DEST, 0x1800))).hexdigest(),
            'shared_flag_after': self.get(FLAG),
            'shared_bank_after': self.get(BANK),
            'events': self.events,
            'modeled_cp15_counts': {a: sum((1 for (x, _) in self.cp if x == a)) for (a, _) in self.cp},
            'executed_pcs': list(map(hx, sorted(self.pcs))),
        }

def check(b):
    if len(b) != EXPECTED_BYTES or hashlib.sha256(b).hexdigest() != PIN:
        raise ValueError('Unsupported prepared payload')
    m = Machine(b)
    m.run(0xd988)
    req([m.get(D + x) for x in (0x14, 0x18, 0x1c)] == [0] * 3, 'reset indices')
    reset_steps = m.n
    # Distinct plane/bank patterns make a wrong source bank observable.
    for plane in range(2):
        for bank in range(3):
            m.u.mem_write(BASE + plane * 0x2400 + bank * 0xc00, struct.pack('<I', 0x10000000 * (plane + 1) + 0x10000 * (bank + 1)) * 768)
    cases = [m.consume('reset-with-no-post-is-empty')]
    for bank in (1, 2, 0):
        cases.append(m.consume(f'post-{bank}-copies-{bank}-reports-{bank}', bank))
    proof = {
        'status': 'PASS',
        'cases': len(cases),
        'payload_sha256': PIN,
        'checker_sha256': hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        'actual_reset_instructions_before_cases': reset_steps,
        'scope': (
            'Actual reset, bank-post callback, b9b0 consumer, division, CPU copy, descriptor '
            'metadata branch and shared publish/DSB instructions. Synthetic unique bank contents, '
            'destination, modeled host flag clear before each post; CP15 cache type fixed32-byte '
            'and MCR effects skipped; actual cache helper MMIO with synthetic immediate completion. '
            'No hardware/cache visibility, worker scheduling, IRQ notification delivery, live '
            'ownership or sound proof.'
        ),
        'max_instructions_per_call': 20000,
        'details': cases,
    }
    return proof

def read_payload(path):
    """Read only one regular, pinned payload; opening a FIFO cannot wait."""
    flags = os.O_RDONLY | os.O_NONBLOCK | os.O_CLOEXEC | os.O_NOFOLLOW
    with os.fdopen(os.open(path, flags), "rb") as source:
        info = os.fstat(source.fileno())
        if not stat.S_ISREG(info.st_mode) or info.st_size != EXPECTED_BYTES:
            raise ValueError("Expected a regular 578048-byte prepared payload")
        data = source.read(EXPECTED_BYTES + 1)
    if len(data) != EXPECTED_BYTES or hashlib.sha256(data).hexdigest() != PIN:
        raise ValueError("Payload hash mismatch; unsupported firmware is not executed")
    return data


def write_proof(path, proof):
    """Create exclusively, including refusal of existing dangling symlinks."""
    flags = os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_CLOEXEC
    with os.fdopen(os.open(path, flags, 0o600), "w", encoding="utf-8") as target:
        json.dump(proof, target, indent=2)
        target.write("\n")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--payload", required=True, type=Path,
                        help="Exact prepared payload; regular file, no symlinks")
    parser.add_argument("--output", required=True, type=Path,
                        help="New JSON path; parent must exist, never overwritten")
    args = parser.parse_args(argv)
    try:
        if os.path.lexists(args.output):
            raise ValueError("Output already exists; choose a new proof path")
        data = read_payload(args.payload)
        proof = check(data)
        write_proof(args.output, proof)
    except (OSError, ValueError, RuntimeError, UcError) as error:
        parser.error(str(error))
    print(f"PASS: {proof['cases']} mixer consumer cases; no TV access; {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
