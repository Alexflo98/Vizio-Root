#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Execute seven bounded reset/IRQ/helper cases from a pinned MG186 payload.

Requires Python 3 and Unicorn. The caller supplies the exact prepared firmware;
no vendor payload or TV connection is included. Synthetic byte-addressed RAM
and pending/mailbox words do not establish physical reset ownership, live worker
exclusion, cache visibility, host aliases, or a reset completion acknowledgment.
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
D = 0x9d1d4
END = 0x7f0000
STACK = 0x7e0000
ARENAS = (0x6bc6f0, 0x6c0ef0, 0x6c56f0)
CALLBACKS = (0xd988, 0xd9a8, 0xd9c8)
ALLOWED_CODE = (
    (0xace8, 0xad44),
    (0x3f08, 0x3f18),
    (0x64a3c, 0x64ae0),
    (0xd974, 0xd9d4),
    (0xa444, 0xa51c),
    (0x12404, 0x12414),
    (0x3cc0, 0x3cd8),
    (0x10208, 0x10430),
    (0x294, 0x2b8),
)

def require(x, m):
    if not x:
        raise RuntimeError(m)

def hx(x):
    return f'0x{x:08x}'

def merged(rows):
    spans = []
    for (a, z) in sorted(rows):
        if spans and a <= spans[-1][1]:
            spans[-1][1] = max(z, spans[-1][1])
        else:
            spans.append([a, z])
    return [[hx(a), hx(z)] for (a, z) in spans]


class Machine:
    def __init__(self, data):
        self.u = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        for (a, z) in [(0, 0x800000), (0x80493000, 0x4000), (0xf0008000, 0x1000)]:
            self.u.mem_map(a, z)
        self.u.mem_write(0, data)
        self.steps = 0
        self.pcs = set()
        self.writes = []
        self.reads = []
        self.calls = []
        self.u.mem_write(0x6bc000, b'\xa5' * 0x20000)
        self.u.mem_write(D, b'\x5a' * (40 * 40))
        for n in range(3):
            self.put(0x80493400 + 4 * (0x7e0 + n), 0x13570000 + n)
            self.put(0x80493400 + 4 * (0x7f0 + n), 0x24680000 + n)
        self.put(0x7f5c0, 0)
        self.u.hook_add(UC_HOOK_CODE, self.code)
        self.u.hook_add(UC_HOOK_MEM_READ, self.read)
        self.u.hook_add(UC_HOOK_MEM_WRITE, self.write)

    def put(self, a, v):
        self.u.mem_write(a, struct.pack('<I', v))

    def get(self, a):
        return struct.unpack('<I', self.u.mem_read(a, 4))[0]

    def code(self, u, a, s, _):
        require(any((x <= a < a + s <= z for (x, z) in ALLOWED_CODE)), f'unexpected PC {a:x}')
        self.steps += 1
        self.pcs.add(a)
        if a in (0x3f08, 0x64a3c):
            self.calls.append({
                'pc': hx(a),
                'r0': hx(u.reg_read(UC_ARM_REG_R0)),
                'r1': hx(u.reg_read(UC_ARM_REG_R1)),
                'r2': hx(u.reg_read(UC_ARM_REG_R2)),
            })

    def read(self, u, t, a, s, v, _):
        if a >= 0xf0000000:
            self.reads.append([hx(a), s, hx(self.get(a)), hx(u.reg_read(UC_ARM_REG_PC))])

    def write(self, u, t, a, s, v, _):
        require(
            (0x6bc000 <= a < a + s <= 0x6dc000)
            or (D <= a < a + s <= D + 40 * 40)
            or (STACK - 256 <= a < a + s <= STACK)
            or (0x9dd9c <= a < a + s <= 0x9ddac)
            or (a in (0x8065c, 0x8a8f4, 0xf0008038)),
            f'unexpected write {a:x}/{s} pc{u.reg_read(UC_ARM_REG_PC):x}',
        )
        self.writes.append((a, s, v, u.reg_read(UC_ARM_REG_PC), self.steps))

    def run(self, entry, args=(), irq=False):
        # Seed SVC stack before selecting the banked IRQ stack.
        self.u.reg_write(UC_ARM_REG_CPSR, 0xd3)
        self.u.reg_write(UC_ARM_REG_SP, STACK)
        self.u.reg_write(UC_ARM_REG_CPSR, 0xd2 if irq else 0xd3)
        if irq:
            self.u.reg_write(UC_ARM_REG_SPSR, 0xd3)
        self.u.reg_write(UC_ARM_REG_SP, STACK)
        self.u.reg_write(UC_ARM_REG_LR, END + (4 if irq else 0))
        for (r, v) in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2), args):
            self.u.reg_write(r, v)
        self.u.emu_start(entry, END, count=20000)
        require(self.u.reg_read(UC_ARM_REG_PC) == END, 'instruction bound reached')
        require(self.u.reg_read(UC_ARM_REG_SP) == STACK, 'stack not restored')

    def result(self, name, bank=None):
        arena = [x for x in self.writes if 0x6bc000 <= x[0] < 0x6dc000]
        out = {
            'name': name,
            'instructions': self.steps,
            'actual_fill_entries': self.calls,
            'data_write_bytes': sum((x[1] for x in arena)),
            'data_write_spans': merged([(x[0], x[0] + x[1]) for x in arena]),
            'mmio_reads': self.reads,
            'mmio_writes': [[hx(a), s, hx(v), hx(p), i] for (a, s, v, p, i) in self.writes if a >= 0xf0000000],
            'descriptor_write_spans': merged([(a, a + s) for (a, s, _, _, _) in self.writes if D <= a < D + 1600]),
            'executed_pcs': list(map(hx, sorted(self.pcs))),
        }
        if bank is not None:
            base = ARENAS[bank]
            require(out['data_write_spans'] == [[hx(base), hx(base + 0x12000)]], 'wrong fill span')
            require(out['data_write_bytes'] == 0x12000, 'wrong fill byte count')
            require(bytes(self.u.mem_read(base, 0x12000)) == bytes(0x12000), 'fill content')
            require(bytes(self.u.mem_read(base - 0x10, 0x10)) == b'\xa5' * 0x10 and bytes(self.u.mem_read(base + 0x12000, 0x10)) == b'\xa5' * 0x10, 'fill canary')
            expected = [base, 3, 0xc00, 2, 1, 0, 0, 0, 0, 0]
            got = [self.get(D + (17 + bank) * 0x28 + 4 * n) for n in range(10)]
            require(got == expected, 'descriptor reset')
            require(CALLBACKS[bank] in self.pcs and 0x3f08 in self.pcs and (0x64a3c in self.pcs), 'helper not actually reached')
            out['descriptor_after'] = list(map(hx, got))
            if out['mmio_writes']:
                require(len(out['mmio_writes']) == 1, 'unexpected output/notification')
                require(out['mmio_writes'][0][0] == '0xf0008038', 'not source clear')
                require(max((x[4] for x in arena)) < out['mmio_writes'][0][4], 'source clear precedes fill')
        for n in range(3):
            require(self.get(0x80493400 + 4 * (0x7e0 + n)) == 0x13570000 + n, 'reset changed old flag')
            require(self.get(0x80493400 + 4 * (0x7f0 + n)) == 0x24680000 + n, 'reset changed old consumed value')
        out['old_shared_flags_and_consumed_words_preserved'] = True
        require(not (0x4654 in self.pcs or 0x3f84 in self.pcs or 0x270 in self.pcs), 'unexpected publish/cache/barrier helper')
        return out

def check(b):
    if len(b) != EXPECTED_BYTES or hashlib.sha256(b).hexdigest() != PIN:
        raise ValueError('Unsupported prepared payload')
    cases = []
    for bank in range(3):
        m = Machine(b)
        m.run(CALLBACKS[bank])
        cases.append(m.result(f'direct-reset-mixer-{bank}', bank))
    for (channel, bank) in [(0, 0), (1, 2)]:
        m = Machine(b)
        pending = 0x10 << channel
        m.put(0xf0008030, pending)
        for (n, v) in enumerate([((10 + bank) << 8) | 6, 3, 0]):
            m.put(0xf0008880 + 0x10 * channel + 4 * n, v)
        m.run(0xa444, irq=True)
        r = m.result(f'full-irq-channel-{channel}-reset-mixer-{bank}', bank)
        require(r['mmio_writes'][0][2] == hx(pending), 'wrong source clear')
        cases.append(r)
    m = Machine(b)
    m.put(0xf0008030, 0x10)
    for (n, v) in enumerate([0xa06, 0xffffffff, 0]):
        m.put(0xf0008880 + 4 * n, v)
    m.run(0xa444, irq=True)
    r = m.result('unmatched-argument-gets-same-source-clear')
    require(r['data_write_bytes'] == 0 and r['mmio_writes'] == [['0xf0008038', 4, '0x00000010', '0x00003cc4', r['mmio_writes'][0][4]]], 'unmatched arg path')
    cases.append(r)
    m = Machine(b)
    start = 0x6bc001
    m.run(0x3f08, [start, 0x37, 3])
    r = m.result('unaligned-helper-three-words-means-twelve-bytes')
    require(r['data_write_spans'] == [[hx(start), hx(start + 12)]] and r['data_write_bytes'] == 12, 'helper unit')
    require(bytes(m.u.mem_read(start, 12)) == b'7' * 12, 'helper fill value')
    require(bytes(m.u.mem_read(start - 1, 1)) == b'\xa5' and bytes(m.u.mem_read(start + 12, 1)) == b'\xa5', 'helper canary')
    cases.append(r)
    proof = {
        'status': 'PASS',
        'cases': len(cases),
        'payload_sha256': PIN,
        'checker_sha256': hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        'scope': (
            'Actual callback, factory helper, memory fill, both dispatchers and full top IRQ '
            'instructions. Synthetic byte-addressed RAM and MMIO input words; no skipped '
            'instructions/callback stubs. No hardware exception delivery, concurrent worker '
            'execution, cache/bus visibility, host address translation or DMA model.'
        ),
        'max_instruction_budget': 20000,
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
    print(f"PASS: {proof['cases']} mixer reset cases; no TV access; {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
