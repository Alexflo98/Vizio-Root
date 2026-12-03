#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify one exact owner-patched APROC read-v1 payload offline.

Runs bounded actual callback/helper/dispatcher/IRQ instructions in Unicorn.
RAM and peripherals are synthetic local memory. DSB is recorded, not emulated
as a physical bus barrier. No vendor payload bytes, hardware access, deployment,
earlier harness imports, or implicit output files are provided.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys

import unicorn
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_ARM
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.arm_const import (
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
    UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
    UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
    UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
    UC_ARM_REG_CPSR, UC_ARM_REG_SPSR,
)

EXPECTED_BYTES = 578048
EXPECTED_SHA256 = '48110e60c4780012b0cc3476c86a1cafde65fd2938c3c9b96accddcfe81eb30f'
PATCH_SHA256 = '16bab6b17953d452c9a4a400be50e9f796af0bff147ca4c8e27733d15a6c575c'
MAILBOX_HELPER_SHA256 = '70258c90708ab674c516dd4a7e918f6e1bf2e0cf11622484adc845235bc4c2b3'
CALLBACK = 0xd70c
IRQ = 0xa444
RECORD = 0x9dd9c
OUTBOX = 0xf0008800
INBOX = 0xf0008880
PENDING = 0xf0008030
ACK = 0xf0008038
HELPER_READ = 0xf0008904
RETURN = 0x7f0000
STACK = 0x704000
LIMIT = 10000
REGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
        UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
        UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
        UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC]
EXEC_RANGES = [(CALLBACK, CALLBACK+64), (0x270, 0x2b8),
               (0x10208, 0x10430), (IRQ, 0xa51c),
               (0x3cc0, 0x3cd8), (0x12404, 0x12414)]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def hx(value):
    return f'0x{value:08x}'


def pinned(data):
    require(len(data) == EXPECTED_BYTES and sha(data) == EXPECTED_SHA256,
            'Unsupported owner-read-v1 payload size or SHA-256')
    require(sha(data[CALLBACK:CALLBACK+64]) == PATCH_SHA256, 'Unexpected replacement')
    require(sha(data[0x270:0x294]) == MAILBOX_HELPER_SHA256, 'Unexpected mailbox helper')
    require(struct.unpack_from('<I', data, 0xdef8)[0] == RECORD, 'Unexpected command-record literal')


class Machine:
    def __init__(self, data, target=0x600000, value=0x12345678, cookie=0x11223344):
        self.u = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        for address, size in [(0, 0x100000), (0x600000, 0x1000),
                              (0x700000, 0x4000), (0xf0000000, 0x10000)]:
            self.u.mem_map(address, size)
        self.u.mem_write(0, data)
        self.events = []
        self.pcs = []
        self.helper_calls = []
        self.software_flags = {struct.unpack_from('<I', data, offset)[0]
                               for offset in (0xa51c, 0xa520, 0x12824)}
        self.targets = {target}
        self.target, self.value, self.cookie = target, value, cookie
        self.stop = None
        self.u.reg_write(UC_ARM_REG_CPSR, 0xd3)
        self.initial_regs = [0x51000000 + index * 0x101 for index in range(13)]
        for reg, value_reg in zip(REGS[:13], self.initial_regs):
            self.u.reg_write(reg, value_reg)
        self.u.reg_write(UC_ARM_REG_SP, STACK)
        self.u.reg_write(UC_ARM_REG_LR, RETURN)
        self.seed_outbox = [0xa5000000 + index for index in range(32)]
        for index, word in enumerate(self.seed_outbox):
            self.put(OUTBOX + 4*index, word)
        self.put(HELPER_READ, 0xabcdef01)
        self.put(0xf0008920, 3)  # Never automatically clear/synthesize admission.
        for offset, word in [(0, 1), (4, 1), (8, target), (12, cookie)]:
            self.put(RECORD + offset, word)
        self.put(target, value)
        self.u.hook_add(UC_HOOK_CODE, self.code)
        self.u.hook_add(UC_HOOK_MEM_READ, self.read)
        self.u.hook_add(UC_HOOK_MEM_WRITE, self.write)

    def put(self, address, value):
        self.u.mem_write(address, struct.pack('<I', value & 0xffffffff))

    def get(self, address):
        return struct.unpack('<I', self.u.mem_read(address, 4))[0]

    def event(self, kind, address=None, value=None, **extra):
        event = {'kind': kind, 'pc': hx(self.u.reg_read(UC_ARM_REG_PC)),
                 'instruction': len(self.pcs)}
        if address is not None:
            event['address'] = hx(address)
        if value is not None:
            event['value'] = hx(value)
        event.update(extra)
        self.events.append(event)

    def code(self, u, address, size, _):
        require(any(lo <= address < hi for lo, hi in EXEC_RANGES),
                f'Unexpected instruction address {hx(address)}')
        if self.stop == address:
            u.emu_stop()
            return
        require(size == 4 and not u.reg_read(UC_ARM_REG_CPSR) & 0x20,
                'Unexpected non-ARM instruction')
        self.pcs.append(address)
        if address == 0x270:
            self.helper_calls.append([u.reg_read(UC_ARM_REG_R0), u.reg_read(UC_ARM_REG_R1)])
        instruction = self.get(address)
        if instruction & 0x0f000f10 != 0x0e000f10:
            return
        require(address in (0xd724, 0xd738), 'Unexpected CP15 instruction')
        key = ((instruction >> 16) & 15, instruction & 15,
               (instruction >> 5) & 7, (instruction >> 21) & 7)
        require(instruction >> 28 == 14 and not instruction & (1 << 20)
                and key == (7, 10, 4, 0), 'Unexpected synchronization encoding')
        operand = u.reg_read(REGS[(instruction >> 12) & 15])
        require(operand == 0, 'DSB operand must be zero')
        self.event('modeled_dsb', value=operand)
        # No CP15, cache, bus, cross-CPU visibility or posted-write semantics.
        u.reg_write(UC_ARM_REG_PC, address+4)

    def read(self, u, access, address, size, value, _):
        if address in self.targets or address >= 0xf0000000:
            require(size == 4, 'Unexpected observation width')
            self.event('read', address, self.get(address))

    def write(self, u, access, address, size, value, _):
        require(size == 4, 'Unexpected write width')
        allowed_ram = (STACK-0x100 <= address < STACK or RECORD <= address < RECORD+16
                       or address in self.software_flags)
        require(allowed_ram or address in (OUTBOX+12, OUTBOX+16, ACK),
                f'Unexpected write {hx(address)}')
        if address >= 0xf0000000:
            self.event('write', address, value)

    def run(self, entry=CALLBACK, stop=None, limit=LIMIT):
        require(0 < limit <= LIMIT, 'Invalid instruction bound')
        self.stop = stop
        self.u.emu_start(entry, RETURN, count=limit)
        expected = RETURN if stop is None else stop
        require(self.u.reg_read(UC_ARM_REG_PC) == expected,
                f'Instruction bound reached at {hx(self.u.reg_read(UC_ARM_REG_PC))}')

    def irq(self, pending, requests):
        for channel, target, value, cookie, command in requests:
            require(channel in (0, 1), 'Unsupported channel')
            self.targets.add(target)
            self.put(target, value)
            for index, word in enumerate([0x100 | command, target, cookie]):
                self.put(INBOX + channel*16 + index*4, word)
        self.put(PENDING, pending)
        self.u.reg_write(UC_ARM_REG_CPSR, 0x92)  # Synthetic IRQ mode, IRQ disabled.
        self.u.reg_write(UC_ARM_REG_SPSR, 0xd3)  # Synthetic saved supervisor mode.
        self.u.reg_write(UC_ARM_REG_SP, STACK)
        self.u.reg_write(UC_ARM_REG_LR, RETURN+4)

    def outbox_unchanged(self):
        for index, word in enumerate(self.seed_outbox):
            if index not in (3, 4):
                require(self.get(OUTBOX+index*4) == word, 'Unexpected response-word overwrite')
        require(self.get(0xf0008920) == 3, 'Invented host-pending clear')

    def report(self, name, **extra):
        return {'name': name, 'instructions': len(self.pcs),
                'events': self.events, 'helper_arguments': self.helper_calls,
                'final_cookie': hx(self.get(OUTBOX+12)),
                'final_data': hx(self.get(OUTBOX+16)), **extra}


def expected_publication(target, value, cookie):
    return [('read', HELPER_READ, 0xabcdef01), ('write', OUTBOX+12, 0),
            ('modeled_dsb', None, 0), ('read', target, value),
            ('read', HELPER_READ, 0xabcdef01), ('write', OUTBOX+16, value),
            ('modeled_dsb', None, 0), ('read', HELPER_READ, 0xabcdef01),
            ('write', OUTBOX+12, cookie)]


def event_values(events):
    return [(e['kind'], int(e['address'], 16) if 'address' in e else None,
             int(e['value'], 16)) for e in events]


def fresh_cookie_only(observed, expected):
    """A deliberately incomplete host predicate for the misuse demonstrations."""
    return expected != 0 and observed == expected


def check(data):
    pinned(data)
    cases = []
    direct = [(0x600000, 0), (0x600004, 0xffffffff),
              (0xf0000c00, 0x10203040), (0xf0000e00, 0x55667788),
              (0xf0001000, 0x89abcdef)]
    for index, (target, value) in enumerate(direct):
        cookie = 0x11223344 + index
        m = Machine(data, target, value, cookie)
        m.run()
        require(event_values(m.events) == expected_publication(target, value, cookie), 'Wrong direct operation order')
        require(m.helper_calls == [[3, 0], [4, value], [3, cookie]], 'Wrong helper calls')
        require([m.u.reg_read(r) for r in REGS[4:12]] == m.initial_regs[4:12], 'Callee-saved register clobber')
        require(m.u.reg_read(UC_ARM_REG_SP) == STACK and m.u.reg_read(UC_ARM_REG_LR) == RETURN, 'Stack/link ABI changed')
        require(m.u.reg_read(UC_ARM_REG_R0) == 1, 'Unexpected pinned-helper return')
        require(m.get(OUTBOX+12) == cookie and m.get(OUTBOX+16) == value, 'Wrong reply')
        m.outbox_unchanged()
        cases.append(m.report(f'direct-ABI-and-single-word-{index}', target=hx(target), value=hx(value)))

    for channel in (0, 1):
        m = Machine(data)
        pending = 0x10 << channel
        m.irq(pending, [(channel, m.target, m.value, m.cookie, 1)])
        m.run(IRQ)
        expected = [('read', PENDING, pending)]
        expected += [('read', INBOX+channel*16+4*i, v) for i, v in enumerate([0x101, m.target, m.cookie])]
        expected += expected_publication(m.target, m.value, m.cookie)
        expected += [('write', ACK, pending)]
        require(event_values(m.events) == expected, 'Wrong full IRQ order')
        require([m.u.reg_read(r) for r in REGS[:13]] == m.initial_regs, 'IRQ register restoration failed')
        require(m.u.reg_read(UC_ARM_REG_CPSR) == 0xd3, 'IRQ exception return mode failed')
        require(m.get(PENDING) == pending, 'Invented pending-register hardware effect')
        m.outbox_unchanged()
        cases.append(m.report(f'full-real-IRQ-channel-{channel}', pending_source_unchanged=True))

    m = Machine(data)
    requests = [(0, 0x600000, 0x10101010, 0xaaaa0001, 1),
                (1, 0x600004, 0x20202020, 0xbbbb0002, 1)]
    m.irq(0x30, requests)
    m.run(IRQ)
    expected = [('read', PENDING, 0x30)]
    for channel, target, value, cookie, command in reversed(requests):
        expected += [('read', INBOX+channel*16+4*i, v) for i, v in enumerate([0x101, target, cookie])]
        expected += expected_publication(target, value, cookie)
    expected += [('write', ACK, 0x30)]
    require(event_values(m.events) == expected, 'Wrong simultaneous-channel publication order')
    require(m.get(OUTBOX+12) == 0xaaaa0001 and m.get(OUTBOX+16) == 0x10101010, 'Ordinary channel did not overwrite other reply')
    m.outbox_unchanged()
    cases.append(m.report('both-pending-channel1-then-channel0-overwrite'))

    m = Machine(data)
    m.irq(0x10, [(0, m.target, m.value, m.cookie, 0xff)])
    m.run(IRQ)
    require(not m.helper_calls and m.get(OUTBOX+12) == m.seed_outbox[3], 'Invalid command generated reply')
    require(event_values(m.events)[-1] == ('write', ACK, 0x10), 'Invalid command lacked ordinary source ACK')
    require(not any(e['kind'] == 'modeled_dsb' for e in m.events), 'Invalid command ran callback')
    cases.append(m.report('invalid-command-ACK-without-read-reply'))

    for stop, label, data_written, barriers in [
        (0xd724, 'after-invalidation-before-first-DSB', False, 0),
        (0xd734, 'after-data-before-second-DSB', True, 1),
        (0xd73c, 'after-second-DSB-before-cookie', True, 2),
    ]:
        m = Machine(data)
        m.run(stop=stop)
        require(m.get(OUTBOX+12) == 0, 'Partial publication has a committed cookie')
        require(m.get(OUTBOX+16) == (m.value if data_written else m.seed_outbox[4]), 'Unexpected staged data')
        require(sum(e['kind'] == 'modeled_dsb' for e in m.events) == barriers, 'Wrong barrier checkpoint')
        require(not fresh_cookie_only(m.get(OUTBOX+12), m.cookie), 'Incomplete reply passed cookie predicate')
        cases.append(m.report(label, stopped_before=hx(stop)))

    m = Machine(data)
    m.irq(0x10, [(0, m.target, m.value, m.cookie, 1)])
    m.run(IRQ, stop=0x3cc0)
    require(m.get(OUTBOX+12) == m.cookie and m.get(OUTBOX+16) == m.value, 'No committed reply before ACK')
    require(not any(e.get('address') == hx(ACK) for e in m.events), 'Source ACK already occurred')
    require(m.get(PENDING) == 0x10 and m.get(0xf0008920) == 3, 'Invented admission effect')
    cases.append(m.report('fresh-cookie-visible-before-source-ACK', next_request_admissible=False))

    m = Machine(data)
    m.put(RECORD+8, 0xe0000000)
    try:
        m.run()
    except UcError:
        require(m.u.reg_read(UC_ARM_REG_PC) == 0xd728, 'Unexpected emulated fault location')
    else:
        raise ValueError('Unmapped target unexpectedly completed')
    require(event_values(m.events) == expected_publication(m.target, m.value, m.cookie)[:3], 'Fault published data or cookie')
    require(m.get(OUTBOX+12) == 0 and m.get(OUTBOX+16) == m.seed_outbox[4], 'Fault did not leave invalidated reply')
    cases.append(m.report('unmapped-target-after-invalidation', limitation='Unicorn unmapped access, not physical abort recovery'))

    m = Machine(data)
    m.put(OUTBOX+12, m.cookie)
    require(fresh_cookie_only(m.get(OUTBOX+12), m.cookie) and not m.pcs, 'Initial-match misuse was not demonstrated')
    require(m.get(OUTBOX+16) != m.value, 'Initial stale data unexpectedly matches')
    cases.append(m.report('misuse-initial-matching-cookie-before-any-execution', host_must_refuse=True))

    m = Machine(data)
    m.run()
    previous_data = m.get(OUTBOX+16)
    m.put(m.target, 0x87654321)
    require(fresh_cookie_only(m.get(OUTBOX+12), m.cookie) and previous_data != m.get(m.target), 'Cookie-reuse stale reply not demonstrated')
    cases.append(m.report('misuse-reused-cookie-accepts-previous-completed-reply', host_must_refuse=True,
                          new_target_value=hx(m.get(m.target)), second_request_executed=False))

    m = Machine(data, cookie=0)
    m.run()
    require(m.get(OUTBOX+12) == 0 and not fresh_cookie_only(0, 0), 'Zero-cookie refusal missing')
    require(event_values(m.events) == expected_publication(m.target, m.value, 0), 'Wrong zero-cookie behavior')
    cases.append(m.report('misuse-zero-cookie-is-not-fresh-completion', callback_validates_cookie=False))

    m = Machine(data)
    try:
        m.run(limit=1)
    except ValueError as error:
        require('Instruction bound reached' in str(error), 'Wrong bounded-run failure')
    else:
        raise ValueError('Instruction cap did not stop execution')
    require(len(m.pcs) == 1 and not m.events, 'Instruction cap failed before MMIO')
    cases.append(m.report('instruction-cap-refuses-incomplete-execution'))

    return {'status': 'PASS', 'cases': len(cases), 'payload_sha256': EXPECTED_SHA256,
            'payload_bytes': len(data), 'patch_sha256': PATCH_SHA256,
            'mailbox_helper_sha256': MAILBOX_HELPER_SHA256,
            'instruction_limit_per_run': LIMIT, 'unicorn_version': unicorn.__version__,
            'python_version': sys.version, 'details': cases,
            'scope': 'Actual owner callback, original mailbox helper, request dispatchers and full IRQ path for supplied pending bits. Synthetic RAM/register state. DSB recorded and skipped; hardware effects are not modeled.',
            'limitations': ['No physical mailbox cross-domain visibility or request-latch/clear contract.',
                'No host adapter, payload boot, target read-safety, timing, stop/drain or audio proof.',
                'No post-write hardware effect synthesized; host pending and APROC pending remain seeded.',
                'Initial-cookie and reuse cases demonstrate why a matching value alone is insufficient.',
                'Both request channels and all response writers require external ownership.']}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--payload', required=True, type=Path, help='Exact patched owner-read-v1 payload')
    parser.add_argument('--output', required=True, type=Path, help='New local JSON proof; never overwritten')
    args = parser.parse_args(argv)
    if args.output.exists() or args.output.is_symlink():
        parser.error('Output already exists; choose a new file')
    if not args.payload.is_file() or args.payload.stat().st_size != EXPECTED_BYTES:
        parser.error('Expected a regular 578048-byte patched payload')
    with args.payload.open('rb') as source:
        data = source.read(EXPECTED_BYTES+1)
    try:
        proof = check(data)
    except (ValueError, UcError) as error:
        parser.error(str(error))
    proof['verifier_sha256'] = sha(Path(__file__).read_bytes())
    with args.output.open('x') as output:
        json.dump(proof, output, indent=2)
        output.write('\n')
    print(json.dumps({'status': proof['status'], 'cases': proof['cases'],
                      'payload_sha256': EXPECTED_SHA256, 'hardware_access': False}))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
