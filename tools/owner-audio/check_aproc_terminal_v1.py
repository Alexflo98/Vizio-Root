#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Independent bounded execution of owner terminal ARM code and real dispatch.

Only explicit regular-file inputs and exclusive output; exact artifact pins.
No device access, vendor-loader imports, generated firmware or implicit files.
Requires Unicorn and Capstone. Synthetic MMIO/DSB models are not hardware proof.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import stat
import struct
import sys

import capstone
import unicorn
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.arm_const import (
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
    UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
    UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
    UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
    UC_ARM_REG_CPSR, UC_ARM_REG_SPSR,
)

BASE_SHA = 'd1e95ed00fef67a265a5ffda8b5b29b32695c5c369501dcd86d0adde6ecf69de'
BASE_SIZE = 578048
EXTENSION_SHA = '7d6a730b0bb7af41255a51e1892dd89fcc9cf09b5b2d928b11a7b97031be5e9d'
ELF_SHA = 'dec2e27b8c0b94fd57166ab8455aa048fcf54a45b74edb3fdccbab8b6182b340'
ENTRY = 0x01800000
EXT_END = 0x01820000
STACK_LOW = 0x0181e000
STACK_TOP = EXT_END
RECORD = 0x9dd9c
IRQ = 0xa444
OUTBOX = 0xf0008800
INBOX = 0xf0008880
PENDING = 0xf0008030
ACK = 0xf0008038
MAILBOX_READ = 0xf0008904
INHERITED_STACK = 0x704000
RETURN = 0x7f0000
REGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
        UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
        UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
        UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC]
LANE_WORDS = {0xf0000c00 + b*0x200 + off for b in range(3) for off in (0, 12)}
LANE_MMIO = LANE_WORDS | {0xf0008034, 0xf0000000}
FACTORY_CODE = [(0x270, 0x2b8), (0xd760, 0xd764), (0x10208, 0x10430),
                (IRQ, 0xa51c), (0x3cc0, 0x3cd8), (0x12404, 0x12414)]
MAX_INSTRUCTIONS = 2_000_000


def require(ok, message):
    if not ok:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def hx(value):
    return f'0x{value:08x}'


def inside(address, size, lo, hi):
    return lo <= address and address + size <= hi


def regular(path, limit):
    path = Path(path)
    require(not path.is_symlink(), 'Input symlinks are not accepted')
    fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    try:
        st = os.fstat(fd)
        require(stat.S_ISREG(st.st_mode) and 0 < st.st_size <= limit,
                'Input must be a bounded nonempty regular file')
        parts, remaining = [], limit+1
        while remaining:
            part = os.read(fd, min(remaining, 65536))
            if not part:
                break
            parts.append(part)
            remaining -= len(part)
        data = b''.join(parts)
        require(len(data) == st.st_size, 'Input changed during read')
        return data
    finally:
        os.close(fd)


class Elf:
    """Only ELF32 little-endian ARM section/symbol extraction; no execution."""
    def __init__(self, data):
        require(len(data) >= 52, 'Truncated ELF32 header')
        require(data[:7] == b'\x7fELF\x01\x01\x01', 'Expected ELF32 little endian')
        require(struct.unpack_from('<HH', data, 16) == (2, 40), 'Expected ARM ET_EXEC')
        self.data = data
        self.entry = struct.unpack_from('<I', data, 24)[0]
        shoff = struct.unpack_from('<I', data, 32)[0]
        size, count, strings = struct.unpack_from('<HHH', data, 46)
        require(size == 40 and count < 256 and strings < count, 'Unsupported section table')
        require(shoff + size*count <= len(data), 'Truncated section table')
        self.sections = []
        for i in range(count):
            fields = struct.unpack_from('<10I', data, shoff+i*size)
            names = ('name_off', 'type', 'flags', 'address', 'offset', 'size',
                     'link', 'info', 'align', 'entsize')
            self.sections.append(dict(zip(names, fields)))
        strsec = self.sections[strings]
        names = self.blob(strsec)
        for s in self.sections:
            s['name'] = self.string(names, s['name_off'])
        self.symbols = {}
        self.all_symbols = []
        for sec in self.sections:
            if sec['type'] != 2:
                continue
            require(sec['entsize'] == 16 and sec['link'] < count, 'Unsupported symbols')
            strings_data = self.blob(self.sections[sec['link']])
            table = self.blob(sec)
            for at in range(0, len(table), 16):
                name, value, extent, info, other, section = struct.unpack_from('<IIIBBH', table, at)
                sym = {'name': self.string(strings_data, name), 'value': value,
                       'size': extent, 'type': info & 15, 'binding': info >> 4,
                       'section': section}
                self.all_symbols.append(sym)
                if sym['name']:
                    self.symbols[sym['name']] = sym
        require(self.entry == ENTRY, 'Unexpected ELF entry')

    def blob(self, sec):
        require(sec['offset']+sec['size'] <= len(self.data), 'Truncated ELF section')
        return self.data[sec['offset']:sec['offset']+sec['size']]

    @staticmethod
    def string(table, offset):
        require(offset < len(table), 'Invalid string offset')
        end = table.find(b'\0', offset)
        require(end >= 0, 'Unterminated string')
        return table[offset:end].decode('ascii')

    def address(self, name):
        require(name in self.symbols, f'Missing symbol {name}')
        return self.symbols[name]['value']

    def function_ranges(self):
        return [(s['value'], s['value']+s['size']) for s in self.all_symbols
                if s['type'] == 2 and s['size'] and ENTRY <= s['value'] < ENTRY+0x10000]

    def validate_load(self, extension):
        require(len(extension) == EXT_END-ENTRY, 'Expected complete zero-staged 128 KiB extension')
        allocated = []
        for sec in self.sections:
            if not sec['flags'] & 2:
                continue
            require(inside(sec['address'], sec['size'], ENTRY, EXT_END),
                    'Allocated section outside extension')
            start = sec['address']-ENTRY
            expected = bytes(sec['size']) if sec['type'] == 8 else self.blob(sec)
            require(extension[start:start+sec['size']] == expected,
                    f'ELF/load mismatch for {sec["name"]}')
            allocated.append({'name': sec['name'], 'address': hx(sec['address']),
                              'bytes': sec['size'], 'flags': sec['flags']})
        require(not [s for s in self.all_symbols if s['section'] == 0 and s['name']],
                'Undefined ELF symbols')
        require(not [s for s in self.sections if s['type'] in (4, 9) and s['size']],
                'Linked ELF still has relocations')
        return allocated


class InterruptedBus(Exception):
    """Explicit harness cut, never a return value from the production MMIO."""


class Machine:
    def __init__(self, base, extension, elf, *, external=False, clear_poll=1,
                 timeout_lane=None, poison_data=False):
        self.base, self.extension, self.elf = base, extension, elf
        self.u = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        for addr, length in [(0, 0x100000), (0x600000, 0x2000),
                             (0x700000, 0x4000), (RETURN, 0x1000), (ENTRY, 0x20000),
                             (0xf0000000, 0x10000)]:
            self.u.mem_map(addr, length)
        self.u.mem_write(0, base)
        self.u.mem_write(ENTRY, extension)
        self.u.mem_write(INHERITED_STACK-0x4000, b'\xa5'*0x4000)
        self.u.mem_write(STACK_LOW, b'\xa5'*(STACK_TOP-STACK_LOW))
        self.context = elf.address('owner_terminal_context')
        self.report_address = elf.address('owner_terminal_report')
        self.context_bytes, self.report_bytes = 48, 668
        if poison_data:
            self.u.mem_write(self.context, b'\xa5'*self.context_bytes)
            self.u.mem_write(self.report_address, b'\xa5'*self.report_bytes)
        self.code_ranges = elf.function_ranges()
        self.park = elf.address('owner_terminal_park_loop')
        self.ro_sections = [(s['address'], s['address']+s['size']) for s in elf.sections
                            if s['flags'] & 2 and not s['flags'] & 1 and s['size']]
        self.flags = {struct.unpack_from('<I', base, off)[0] for off in (0xa51c, 0xa520, 0x12824)}
        for addr in self.flags:
            self.put(addr, 0)
        self.events, self.pcs, self.calls, self.mmio = [], [], [], []
        self.symbol_by_address = {s['value']: s['name'] for s in elf.all_symbols
                                  if s['type'] == 2 and s['size']}
        self.function_hits = {}
        self.function_calls = {}
        self.entered = False
        self.entry_instruction = None
        self.first_owned_access = None
        self.first_masked_instruction = None
        self.sp_low = STACK_TOP
        self.stack_access_low = STACK_TOP
        self.stack_access_high = STACK_LOW
        self.access_counts = {'read': 0, 'write': 0}
        self.stop_reason = None
        self.stop_at = None
        self.inject = None
        self.injected = False
        self.interrupt_bus = None
        self.after_write_interrupt = False
        self.helper_mode = False
        self.reader_mode = False
        self.reader_target = 0x600000
        self.helper_fixture = (0x600000, 0x602000)
        self.owner_access_check = True
        self.external = external
        self.clear_poll = clear_poll
        self.timeout_lane = timeout_lane
        self.current_lane = None
        self.status_seen = False
        self.poll_reads = 0
        self.lane_requests = []
        self.lane_clear_events = []
        self.seed_outbox = [0x51510000+i for i in range(32)]
        for i, v in enumerate(self.seed_outbox):
            self.put(OUTBOX+4*i, v)
        self.put(MAILBOX_READ, 0xabcdef01)
        self.put(0xf0008920, 3)
        self.put(PENDING, 0)
        self.put(0xf0008034, 0xfedcffff)
        self.put(0xf0000000, 0xdeadbeff)
        self.initial_lane_words = {}
        for bank in range(3):
            for offset in (0, 12):
                word = (0x00f00000 if offset == 0 else 0x00300000)
                word |= 0x00004255 + bank*0x100 + offset
                if external:
                    word |= 0x20000
                addr = 0xf0000c00 + 0x200*bank + offset
                self.put(addr, word)
                self.initial_lane_words[addr] = word
        self.u.hook_add(UC_HOOK_CODE, self.code)
        self.u.hook_add(UC_HOOK_MEM_READ, self.read)
        self.u.hook_add(UC_HOOK_MEM_WRITE, self.write)
        self.seed_registers(0x92, INHERITED_STACK)
        self.request()

    def put(self, address, value):
        self.u.mem_write(address, struct.pack('<I', value & 0xffffffff))

    def get(self, address):
        return struct.unpack('<I', self.u.mem_read(address, 4))[0]

    def seed_registers(self, cpsr, stack):
        self.u.reg_write(UC_ARM_REG_CPSR, cpsr)
        for i, reg in enumerate(REGS[:13]):
            self.u.reg_write(reg, 0xbad10000+i*0x101)
        self.u.reg_write(UC_ARM_REG_SP, stack)
        self.u.reg_write(UC_ARM_REG_LR, RETURN+4)
        self.u.reg_write(UC_ARM_REG_SPSR, 0xd3)

    def request(self, type_=1, command=3, budget=2, cookie=0x11223344):
        self.cookie = cookie
        for i, v in enumerate((type_, command, budget, cookie)):
            self.put(RECORD+4*i, v)

    def irq(self, channel=0, budget=2, cookie=0x11223344, both=False):
        self.cookie = cookie
        self.put(PENDING, 0x30 if both else 0x10 << channel)
        for ch in (0, 1):
            for i, v in enumerate((0x103, budget, cookie if ch == channel else 0x55667788)):
                self.put(INBOX+ch*16+4*i, v)
        self.seed_registers(0x92, INHERITED_STACK)

    def event(self, kind, address=None, value=None, **fields):
        e = {'kind': kind, 'instruction': len(self.pcs),
             'pc': hx(self.u.reg_read(UC_ARM_REG_PC))}
        if address is not None:
            e['address'] = hx(address)
        if value is not None:
            e['value'] = hx(value & 0xffffffff)
        e.update(fields)
        self.events.append(e)
        return e

    def code(self, u, address, size, _):
        if address == RETURN and (self.helper_mode or self.reader_mode):
            self.stop_reason = 'reader-IRQ-return' if self.reader_mode else 'helper-return'
            u.emu_stop()
            return
        if self.after_write_interrupt:
            self.stop_reason = 'modeled-interruption-after-MMIO-write-effect'
            u.emu_stop()
            return
        if self.stop_at and self.stop_at(self):
            self.stop_reason = 'requested-prefix'
            u.emu_stop()
            return
        require(size == 4 and address % 4 == 0 and not u.reg_read(UC_ARM_REG_CPSR) & 0x20,
                'Unexpected non-ARM instruction')
        owner_code = any(lo <= address < hi for lo, hi in self.code_ranges)
        factory_code = any(lo <= address < hi for lo, hi in FACTORY_CODE)
        if self.reader_mode and 0xd70c <= address < 0xd74c:
            factory_code = True
        require(owner_code or factory_code, f'Instruction outside declared code: {hx(address)}')
        if self.entered:
            require(owner_code or 0x270 <= address < 0x294,
                    f'Factory continuation after terminal entry: {hx(address)}')
        if address == ENTRY:
            require(not self.entered, 'Terminal entry repeated')
            self.entered = True
            self.entry_instruction = len(self.pcs)
            self.event('terminal_entry', value=u.reg_read(UC_ARM_REG_CPSR),
                       inherited_sp=hx(u.reg_read(UC_ARM_REG_SP)))
        if self.inject and not self.injected:
            self.inject(self, address)
        if (self.interrupt_bus and self.interrupt_bus[0] == 'write-before'
                and self.get(address) == 0xe5812000
                and u.reg_read(UC_ARM_REG_R1) == self.interrupt_bus[1]):
            # Stop before the actual STR. A Unicorn memory hook runs too late
            # to promise that raising there prevents the synthetic store.
            self.event('modeled_execution_cut_before_MMIO_store', self.interrupt_bus[1],
                       u.reg_read(UC_ARM_REG_R2))
            self.stop_reason = 'modeled-interruption-before-MMIO-instruction'
            u.emu_stop()
            return
        if self.entered and u.reg_read(UC_ARM_REG_CPSR) & 0xc0 == 0xc0:
            if self.first_masked_instruction is None:
                self.first_masked_instruction = len(self.pcs)
        self.pcs.append(address)
        if address in self.symbol_by_address:
            name = self.symbol_by_address[address]
            self.function_hits[name] = self.function_hits.get(name, 0)+1
            symbol = self.elf.symbols[name]
            previous = self.pcs[-2] if len(self.pcs) > 1 else None
            if previous is None or not symbol['value'] <= previous < symbol['value']+symbol['size']:
                self.function_calls[name] = self.function_calls.get(name, 0)+1
        if self.entered:
            sp = u.reg_read(UC_ARM_REG_SP)
            if STACK_LOW <= sp <= STACK_TOP:
                self.sp_low = min(self.sp_low, sp)
        if address == self.park:
            instruction = self.get(address)
            require(instruction == 0xeafffffe, 'Park is not an unconditional ARM self-loop')
            self.stop_reason = 'terminal-park'
            u.emu_stop()
            return
        if address == 0x270:
            call = [u.reg_read(UC_ARM_REG_R0), u.reg_read(UC_ARM_REG_R1)]
            self.calls.append(call)
            self.event('factory_helper', index=call[0], value=call[1])
        instruction = self.get(address)
        if instruction & 0x0f000f10 == 0x0e000f10:
            key = ((instruction >> 16) & 15, instruction & 15,
                   (instruction >> 5) & 7, (instruction >> 21) & 7)
            require((owner_code or self.reader_mode and address in (0xd724, 0xd738))
                    and instruction >> 28 == 14 and not instruction & (1 << 20)
                    and key == (7, 10, 4, 0), 'Unexpected coprocessor instruction')
            value = u.reg_read(REGS[(instruction >> 12) & 15])
            require(value == 0, 'Nonzero DSB operand')
            self.event('modeled_dsb', value=0)
            u.reg_write(UC_ARM_REG_PC, address+4)

    def owned_access(self, address, size, write=False):
        context = inside(address, size, self.context, self.context+self.context_bytes)
        report = inside(address, size, self.report_address, self.report_address+self.report_bytes)
        stack = inside(address, size, STACK_LOW, STACK_TOP)
        if context or report or stack:
            if self.owner_access_check:
                require(self.entered, 'Owned data accessed before terminal entry')
                if self.first_owned_access is None:
                    cpsr = self.u.reg_read(UC_ARM_REG_CPSR)
                    require(cpsr & 0x2ff == 0xd2, 'First owned mutable access precedes entry admission')
                    require(self.first_masked_instruction is not None,
                            'First mutable access before IRQ/FIQ masking')
                    self.first_owned_access = len(self.pcs)
                    self.event('first_owned_mutable_access', address, cpsr)
            if stack:
                self.stack_access_low = min(self.stack_access_low, address)
                self.stack_access_high = max(self.stack_access_high, address+size)
            return True
        return False

    def read(self, u, access, address, size, value, _):
        self.access_counts['read'] += 1
        owned = self.owned_access(address, size)
        fixture = self.helper_mode and inside(address, size, *self.helper_fixture)
        if self.reader_mode and address == self.reader_target:
            fixture = True
        ro = any(inside(address, size, lo, hi) for lo, hi in self.ro_sections)
        record = inside(address, size, RECORD, RECORD+16)
        factory_ram = not self.entered and (inside(address, size, 0, len(self.base)) or
                       inside(address, size, INHERITED_STACK-0x100, INHERITED_STACK))
        helper_literal = inside(address, size, 0x2b8, 0x2bc)
        mmio = address in LANE_MMIO or address == MAILBOX_READ
        pre_mmio = not self.entered and (address == PENDING or
                   address in {INBOX+ch*16+i*4 for ch in (0, 1) for i in range(3)})
        require(owned or fixture or ro or record or factory_ram or helper_literal or mmio or pre_mmio,
                f'Read outside declared spans: {hx(address)} size {size}')
        if self.reader_mode and address == self.reader_target and address < 0xf0000000:
            require(size == 4, 'Reader target load is not one word')
            self.event('read', address, self.get(address))
        if address >= 0xf0000000:
            require(size == 4, 'MMIO read is not 32-bit')
            if self.interrupt_bus == ('read', address):
                self.event('modeled_bus_interruption_before_read', address)
                raise InterruptedBus()
            if address in LANE_WORDS and self.current_lane is not None:
                bank, lane, active_address, bit = self.current_lane
                require(address == active_address, 'Read moved to another lane before completion')
                if not self.status_seen:
                    self.status_seen = True
                elif self.external:
                    self.poll_reads += 1
                    if self.poll_reads >= self.clear_poll and (bank, lane) != self.timeout_lane:
                        old = self.get(address)
                        self.put(address, old & ~bit)
                        self.lane_clear_events.append([bank, lane, self.poll_reads])
                        self.event('modeled_external_request_clear', address, old & ~bit,
                                   bank=bank, lane=lane)
            e = self.event('read', address, self.get(address))
            self.mmio.append(e)
            # A completed clear poll is followed by the next lane's initial read.
            if address in LANE_WORDS and self.current_lane is not None and self.status_seen:
                bit = self.current_lane[3]
                if not self.get(address) & bit:
                    self.current_lane = None

    def write(self, u, access, address, size, value, _):
        self.access_counts['write'] += 1
        owned = self.owned_access(address, size, write=True)
        fixture = self.helper_mode and inside(address, size, *self.helper_fixture)
        factory_ram = not self.entered and (inside(address, size, INHERITED_STACK-0x100, INHERITED_STACK)
                      or inside(address, size, RECORD, RECORD+16) or address in self.flags)
        mmio = address in LANE_MMIO or address in (OUTBOX+12, OUTBOX+16)
        if self.reader_mode and not self.entered and address == ACK:
            mmio = True
        require(owned or fixture or factory_ram or mmio,
                f'Write outside declared spans: {hx(address)} size {size}')
        if address >= 0xf0000000:
            require(size == 4, 'MMIO write is not 32-bit')
            self.mmio.append(self.event('write', address, value))
            if address in LANE_WORDS:
                newly_set = (value & ~self.get(address)) & 0xf0000000
                if newly_set:
                    require(newly_set & (newly_set-1) == 0, 'More than one new request bit')
                    bank = (address-0xf0000c00)//0x200
                    lane = newly_set.bit_length()-29 + (4 if address & 0xf else 0)
                    require(self.current_lane is None, 'A new lane started before the prior clear')
                    self.current_lane = (bank, lane, address, newly_set)
                    self.status_seen = False
                    self.poll_reads = 0
                    self.lane_requests.append([bank, lane])
            if self.interrupt_bus == ('write-after', address):
                self.after_write_interrupt = True

    def run(self, entry=ENTRY, limit=MAX_INSTRUCTIONS):
        require(0 < limit <= MAX_INSTRUCTIONS, 'Invalid instruction cap')
        try:
            self.u.emu_start(entry, 0xffffffff, count=limit)
        except InterruptedBus:
            self.stop_reason = 'modeled-bus-interruption'
        require(self.stop_reason is not None,
                f'Instruction cap reached at {hx(self.u.reg_read(UC_ARM_REG_PC))}')

    def context_words(self):
        names = ('magic', 'entry_cpsr', 'type', 'command', 'polls', 'cookie',
                 'guard_checks', 'guard_limit', 'active', 'phase', 'result', 'reserved')
        return dict(zip(names, struct.unpack('<12I', self.u.mem_read(self.context, 48))))

    def lane_report(self):
        words = struct.unpack('<167I', self.u.mem_read(self.report_address, 668))
        banks = []
        for b in range(3):
            at = b*52
            lanes = []
            for n in range(6):
                fields = ('valid', 'initial_control', 'status_control', 'software_control',
                          'poll_control', 'polls_attempted', 'path', 'completed')
                lanes.append(dict(zip(fields, words[at+4+n*8:at+12+n*8])))
            banks.append(dict(zip(('masks_read', 'masks_written', 'irq_before', 'local_before'),
                                   words[at:at+4]), lanes=lanes))
        fields = ('phase', 'current_bank', 'current_lane', 'max_polls_per_lane',
                  'reads_attempted', 'writes_attempted', 'writes_accepted', 'lanes_completed',
                  'last_address', 'write_failed', 'callback_result')
        return dict(zip(fields, words[156:]), banks=banks)

    def invariants(self):
        require(self.get(0xf0008920) == 3, 'Invented host pending-clear relationship')
        if not self.reader_mode:
            require(not [e for e in self.mmio if e.get('address') == hx(ACK)], 'Factory source ACK reached')
        for i, value in enumerate(self.seed_outbox):
            if i not in (3, 4):
                require(self.get(OUTBOX+4*i) == value, 'Unexpected mailbox word changed')
        if self.stop_reason == 'terminal-park':
            cpsr = self.u.reg_read(UC_ARM_REG_CPSR)
            if cpsr & 0x1f != 0x10:
                require(cpsr & 0xc0 == 0xc0, 'Privileged terminal park lost IRQ/FIQ masking')

    def result(self, name, **extra):
        self.invariants()
        return {'name': name, 'instructions': len(self.pcs), 'stop': self.stop_reason,
                'pc': hx(self.u.reg_read(UC_ARM_REG_PC)),
                'cpsr': hx(self.u.reg_read(UC_ARM_REG_CPSR)),
                'entry_instruction': self.entry_instruction,
                'first_masked_instruction': self.first_masked_instruction,
                'first_owned_mutable_access': self.first_owned_access,
                'stack_lowest_sp': hx(self.sp_low),
                'stack_access_span': [hx(self.stack_access_low), hx(self.stack_access_high)]
                    if self.stack_access_high > self.stack_access_low else None,
                'stack_bytes_below_top': STACK_TOP-self.sp_low,
                'access_counts': self.access_counts, 'function_entry_visits': self.function_hits,
                'function_calls': self.function_calls,
                'helper_calls': self.calls, 'events': self.events,
                'cookie': hx(self.get(OUTBOX+12)), 'status': hx(self.get(OUTBOX+16)),
                'context': self.context_words(), 'report': self.lane_report(), **extra}


def static_audit(elf, extension):
    allocated = elf.validate_load(extension)
    require(elf.address('owner_terminal_context') == 0x1810000 and
            elf.symbols['owner_terminal_context']['size'] == 48 and
            elf.address('owner_terminal_report') == 0x1810100 and
            elf.symbols['owner_terminal_report']['size'] == 668,
            'Unexpected context/report ABI')
    require(elf.address('__owner_stack_bottom') == STACK_LOW and
            elf.address('__owner_stack_top') == STACK_TOP, 'Unexpected stack symbols')
    ops = struct.unpack_from('<4I', extension, elf.address('owner_terminal_ops')-ENTRY)
    require(ops == tuple(elf.address(n) for n in ('owner_terminal_context',
            'owner_terminal_read', 'owner_terminal_write', 'owner_terminal_guard')),
            'Linked immutable callback table does not match audited functions')
    md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM)
    md.detail = True
    mapping = sorted((s['value'], s['name']) for s in elf.all_symbols
                     if s['name'] in ('$a', '$d') and ENTRY <= s['value'] < ENTRY+0x10000)
    direct, indirect, instructions = [], [], []
    frames = {s['name']: 0 for s in elf.all_symbols if s['type'] == 2 and s['size']}
    returns, barriers, state_writes = [], [], []
    function_ranges = elf.function_ranges()
    for i, (lo, kind) in enumerate(mapping):
        if kind != '$a':
            continue
        hi = mapping[i+1][0] if i+1 < len(mapping) else max(end for _, end in function_ranges)
        for ins in md.disasm(extension[lo-ENTRY:hi-ENTRY], lo):
            instructions.append(f'{ins.address:08x}: {ins.mnemonic} {ins.op_str}')
            require(not ins.mnemonic.startswith('v'),
                    'Unexpected VFP/NEON instruction')
            owners = [s for s in elf.all_symbols if s['type'] == 2 and s['size']
                      and s['value'] <= ins.address < s['value']+s['size']]
            require(bool(owners), 'Instruction outside a sized linked function')
            owner = min(owners, key=lambda s: s['size'])['name']
            if ins.mnemonic == 'push':
                frames[owner] += 4*len(ins.operands)
            if ins.mnemonic == 'sub' and ins.op_str.startswith('sp, sp, #'):
                frames[owner] += ins.operands[2].imm
            if capstone.arm.ARM_REG_SP in ins.regs_access()[1]:
                require(ins.mnemonic in ('push', 'pop') or
                        ins.mnemonic in ('add', 'sub') and ins.op_str.startswith('sp, sp, #') or
                        owner == 'owner_terminal_entry' and ins.mnemonic == 'ldr' and ins.op_str.startswith('sp,'),
                        'Unexpected dynamic SP adjustment')
            if ins.mnemonic in ('bl', 'blx'):
                if ins.operands[0].type == capstone.arm.ARM_OP_IMM:
                    target = ins.operands[0].imm
                    require(target == 0x270 or any(a <= target < b for a, b in function_ranges),
                            'Call leaves declared linked functions/helper')
                    direct.append({'pc': hx(ins.address), 'target': hx(target)})
                else:
                    core = elf.symbols['owner_aproc_stop_lane_requests']
                    require(core['value'] <= ins.address < core['value']+core['size'],
                            'Indirect call outside the known core')
                    indirect.append({'pc': hx(ins.address), 'operand': ins.op_str})
            if ins.mnemonic.startswith('bx') or (ins.mnemonic.startswith('pop') and 'pc' in ins.op_str):
                returns.append({'pc': hx(ins.address), 'instruction': f'{ins.mnemonic} {ins.op_str}'})
            if ins.mnemonic == 'mcr':
                barriers.append({'pc': hx(ins.address), 'instruction': ins.op_str})
            if ins.mnemonic == 'msr':
                state_writes.append({'pc': hx(ins.address), 'instruction': ins.op_str})
            require(ins.mnemonic not in ('wfi', 'svc', 'swi', 'srs', 'rfe'), 'Forbidden resident instruction')
    require(frames['owner_aproc_stop_lane_requests'] == 736 and
            all(frames[n] == 8 for n in ('owner_terminal_guard', 'owner_terminal_read', 'owner_terminal_write'))
            and all(v == 0 for n, v in frames.items() if n not in
                    ('owner_aproc_stop_lane_requests', 'owner_terminal_guard', 'owner_terminal_read', 'owner_terminal_write')),
            'Unexpected linked function stack allocation')
    return {'allocated_sections': allocated, 'immutable_ops_words': [hx(x) for x in ops],
            'direct_calls': direct, 'indirect_calls': indirect,
            'normal_function_returns': returns, 'cp15_instructions': barriers,
            'cpsr_writes': state_writes, 'disassembly': instructions, 'derived_function_frames': frames,
            'stack_bound': {'core_frame': 736, 'maximum_callback_frame': 8,
                            'main_and_runtime_helpers_frame': 0,
                            'total_bytes': 744, 'allocated_bytes': 8192,
                            'basis': 'Decoded emitted SP adjustments and linked call graph; runtime checked independently'}}


def check_success(m, budget, external=False, clear_poll=1):
    require(m.stop_reason == 'terminal-park', 'Success did not park')
    require(m.calls == [[3, 0], [4, 0], [3, m.cookie]], 'Wrong terminal publication')
    require(m.get(OUTBOX+12) == m.cookie and m.get(OUTBOX+16) == 0, 'Wrong committed success')
    report = m.lane_report()
    require(report['phase'] == 8 and report['current_bank'] == 3 and report['current_lane'] == 6
            and report['lanes_completed'] == 18, 'Wrong successful report')
    require(report['max_polls_per_lane'] == budget and not report['write_failed']
            and not report['callback_result'], 'Wrong successful report bounds/errors')
    require(m.lane_requests == [[b, n] for b in range(3) for n in range(6)], 'Wrong bank/lane order')
    expected_reads = 6+18*((2+clear_poll) if external else 4)
    expected_writes = 24 if external else 42
    require(report['reads_attempted'] == expected_reads and
            report['writes_attempted'] == report['writes_accepted'] == expected_writes,
            'Wrong bounded IO counts')
    for bank in report['banks']:
        require(bank['masks_read'] == bank['masks_written'] == 3, 'Missing source masks')
        for lane in bank['lanes']:
            require(lane['valid'] == (11 if external else 15) and lane['completed'] == 1
                    and lane['path'] == (2 if external else 1)
                    and lane['polls_attempted'] == (clear_poll if external else 1),
                    'Wrong lane observation/path')
    expected_irq = 0xfedcffff & ~(0x800 | 0x2000 | 0x4000)
    require(m.get(0xf0008034) == expected_irq and m.get(0xf0000000) == 0x1f,
            'Wrong final bank source masks')
    for address, initial in m.initial_lane_words.items():
        enable_mask = 0xf00000 if address & 15 == 0 else 0x300000
        require(m.get(address) == (initial & ~enable_mask & ~0xff),
                'Wrong final shifted lane words/unrelated bits')
    c = m.context_words()
    require(c['phase'] == 4 and c['active'] == 0 and c['result'] == 0
            and c['guard_checks'] == expected_reads+expected_writes+1
            and c['guard_limit'] == 103+18*budget, 'Wrong terminal context/guard budget')
    require(m.function_calls.get('__aeabi_memclr8') == 3 and
            m.function_calls.get('__aeabi_memcpy4') == 1, 'Actual memory helpers not executed')
    require(m.sp_low == STACK_TOP-744, 'Unexpected actual stack high-water')
    # Preserve the original discarded-read helper and exact publication fences.
    filtered = [(e['kind'], e.get('address'), e.get('value')) for e in m.events
                if e['kind'] == 'modeled_dsb' or e.get('address') in
                (hx(MAILBOX_READ), hx(OUTBOX+12), hx(OUTBOX+16))]
    expected = [('read', hx(MAILBOX_READ), hx(0xabcdef01)), ('write', hx(OUTBOX+12), hx(0)),
                ('modeled_dsb', None, hx(0)),
                ('read', hx(MAILBOX_READ), hx(0xabcdef01)), ('write', hx(OUTBOX+16), hx(0)),
                ('modeled_dsb', None, hx(0)),
                ('read', hx(MAILBOX_READ), hx(0xabcdef01)), ('write', hx(OUTBOX+12), hx(m.cookie))]
    require(filtered == expected, 'Wrong helper read/publication/barrier order')


def helper_cases(base, extension, elf):
    records = []
    for helper, length in [('__aeabi_memclr8', 0), ('__aeabi_memclr8', 668),
                           ('__aeabi_memclr8', 7), ('__aeabi_memcpy4', 0),
                           ('__aeabi_memcpy4', 668), ('__aeabi_memcpy4', 7)]:
        m = Machine(base, extension, elf)
        m.helper_mode = True
        m.owner_access_check = False
        dest, source = 0x600100, 0x601100
        m.u.mem_write(dest-8, b'\x5a'*(length+16))
        data = bytes((i*17+3) & 255 for i in range(length))
        m.u.mem_write(source, data or b'\x01')
        m.seed_registers(0xd2, STACK_TOP)
        saved = [m.u.reg_read(reg) for reg in REGS[4:12]]
        m.u.reg_write(UC_ARM_REG_R0, dest)
        m.u.reg_write(UC_ARM_REG_R1, length if helper == '__aeabi_memclr8' else source)
        m.u.reg_write(UC_ARM_REG_R2, length)
        m.u.reg_write(UC_ARM_REG_LR, RETURN)
        m.run(elf.address(helper))
        require(bytes(m.u.mem_read(dest, length)) == (bytes(length) if 'memclr' in helper else data),
                'Incorrect exact-byte memory helper')
        require(bytes(m.u.mem_read(dest-8, 8)) == b'\x5a'*8 and
                bytes(m.u.mem_read(dest+length, 8)) == b'\x5a'*8, 'Memory helper crossed tail canary')
        require([m.u.reg_read(reg) for reg in REGS[4:12]] == saved and
                m.u.reg_read(UC_ARM_REG_SP) == STACK_TOP, 'Memory helper ABI clobber')
        records.append({'helper': helper, 'bytes': length, 'instructions': len(m.pcs),
                        'exact_tail_and_canaries': True, 'callee_saved_and_sp_preserved': True})
    return {'name': 'actual-memory-helper-exact-count-and-tail', 'subcases': records}


def check(base, extension, elf):
    cases = []
    for channel in (0, 1):
        m = Machine(base, extension, elf)
        m.reader_mode = True
        # Exception return selects the independently banked SVC stack.
        m.u.reg_write(UC_ARM_REG_CPSR, 0xd3)
        m.u.reg_write(UC_ARM_REG_SP, INHERITED_STACK)
        m.irq(channel, cookie=0x44332211+channel)
        initial_regs = [m.u.reg_read(r) for r in REGS[:13]]
        target, value = m.reader_target, 0x1234abcd+channel
        for i, word in enumerate((0x101, target, m.cookie)):
            m.put(INBOX+16*channel+4*i, word)
        m.put(target, value)
        m.run(IRQ)
        require(not m.entered and m.stop_reason == 'reader-IRQ-return', 'Read regression entered terminal code')
        require(m.calls == [[3, 0], [4, value], [3, m.cookie]], 'Read regression reply changed')
        expected = [('read', PENDING, 0x10 << channel)]
        expected += [('read', INBOX+16*channel+4*i, word)
                     for i, word in enumerate((0x101, target, m.cookie))]
        expected += [('read', MAILBOX_READ, 0xabcdef01), ('write', OUTBOX+12, 0),
                     ('modeled_dsb', None, 0), ('read', target, value),
                     ('read', MAILBOX_READ, 0xabcdef01), ('write', OUTBOX+16, value),
                     ('modeled_dsb', None, 0), ('read', MAILBOX_READ, 0xabcdef01),
                     ('write', OUTBOX+12, m.cookie), ('write', ACK, 0x10 << channel)]
        actual = [(e['kind'], int(e['address'], 16) if 'address' in e else None,
                   int(e['value'], 16)) for e in m.events
                  if e['kind'] in ('read', 'write', 'modeled_dsb')]
        require(actual == expected, 'Combined-base read dispatch/IRQ regression changed operation order')
        require([m.u.reg_read(r) for r in REGS[:13]] == initial_regs and
                m.u.reg_read(UC_ARM_REG_SP) == INHERITED_STACK and
                m.u.reg_read(UC_ARM_REG_CPSR) == 0xd3, 'Read IRQ restoration changed')
        m.invariants()
        require(m.get(PENDING) == 0x10 << channel, 'Source ACK invented pending-clear effect')
        cases.append({'name': f'combined-base-read-v1-regression-full-IRQ-channel-{channel}',
                      'instructions': len(m.pcs), 'events': m.events,
                      'helper_calls': m.calls, 'real_factory_IRQ_ACK_and_return': True,
                      'does_not_establish_existing_host_reader_image_pin_compatibility': True})
    for channel in (0, 1):
        m = Machine(base, extension, elf, poison_data=True)
        m.irq(channel, budget=1)
        m.run(IRQ)
        check_success(m, 1)
        require(0xd760 in m.pcs, 'Real command3 dispatch/branch not executed')
        cases.append(m.result(f'full-IRQ-channel-{channel}-software-clear',
                              poison_inherited_registers_and_stack=True, poisoned_owned_data=True))
    m = Machine(base, extension, elf, external=True, clear_poll=2)
    m.irq(0, budget=2)
    m.run(IRQ)
    check_success(m, 2, True, 2)
    cases.append(m.result('full-IRQ-external-model-clears-on-second-poll',
                          model='External clearing is a fixture, not hardware acceptance/drain'))
    m = Machine(base, extension, elf)
    m.irq(1, budget=1024, both=True)
    m.run(IRQ)
    check_success(m, 1024)
    require(not [e for e in m.mmio if e['kind'] == 'read' and
                 int(e['address'], 16) in (INBOX, INBOX+4, INBOX+8)],
            'Channel0 processed after channel1 terminal entry')
    cases.append(m.result('both-pending-channel1-terminal-prevents-channel0',
                          untouched_channel0=True, maximum_admitted_budget=True))
    m = Machine(base, extension, elf)
    m.seed_registers(0x12, 0xdeadbeec)
    m.request(budget=2)
    m.run()
    check_success(m, 2)
    require(m.first_masked_instruction == 3 and m.first_owned_access > 9,
            'Owned access occurred before mask/admission/owned-SP setup')
    cases.append(m.result('direct-entry-poisoned-unmapped-inherited-SP-and-unmasked-IRQ'))

    for name, kwargs in [('bad-type', {'type_': 2}), ('bad-command', {'command': 1}),
                         ('zero-budget', {'budget': 0}), ('budget-over-limit', {'budget': 1025})]:
        m = Machine(base, extension, elf)
        m.request(**kwargs)
        m.run()
        require(m.calls == [[3, 0], [4, 0xffffffff], [3, m.cookie]], 'Invalid request not terminal-invalid')
        require(not [e for e in m.mmio if int(e['address'], 16) in LANE_MMIO],
                'Invalid request performed lane MMIO')
        require(not m.function_hits.get('owner_aproc_stop_lane_requests') and
                bytes(m.u.mem_read(m.report_address, 668)) == bytes(668), 'Invalid request ran core')
        cases.append(m.result(f'direct-{name}-publishes-invalid', direct_misuse=name in ('bad-type', 'bad-command')))
    m = Machine(base, extension, elf)
    m.irq(1, cookie=0)
    m.run(IRQ)
    require(not m.calls and not [e for e in m.mmio if e['kind'] == 'write'], 'Cookie0 caused device writes')
    cases.append(m.result('full-IRQ-zero-cookie-no-publication-or-lane-IO'))

    for name, cpsr in [('SVC', 0x13), ('SYS', 0x1f), ('USER', 0x10), ('IRQ-big-endian', 0x292)]:
        m = Machine(base, extension, elf, poison_data=True)
        m.seed_registers(cpsr, 0xdeadbeec)
        before = bytes(m.u.mem_read(m.context, 48))
        m.run()
        require(m.first_owned_access is None and not m.calls and not m.mmio,
                'Malformed entry touched owned mutable/MMIO state')
        require(bytes(m.u.mem_read(m.context, 48)) == before and
                m.u.reg_read(UC_ARM_REG_SP) == 0xdeadbeec, 'Malformed entry changed data/SP')
        cases.append(m.result(f'malformed-entry-{name}-register-only-park',
                              user_mode_mask_not_guaranteed=name == 'USER'))

    m = Machine(base, extension, elf, external=True, timeout_lane=(2, 5))
    m.irq(0, budget=3)
    m.run(IRQ)
    r = m.lane_report()
    require(m.calls == [[3, 0], [4, 0xfffffffc], [3, m.cookie]], 'Timeout not published terminally')
    require(r['lanes_completed'] == 17 and r['phase'] == 6 and r['current_bank'] == 2
            and r['current_lane'] == 5 and r['banks'][2]['lanes'][5]['polls_attempted'] == 3,
            'Wrong partial last-lane timeout report')
    require(r['writes_attempted'] == r['writes_accepted'] == 24 and
            r['banks'][2]['lanes'][5]['completed'] == 0, 'Timeout performed cleanup/rearm')
    cases.append(m.result('last-lane-bounded-timeout-retains-partial-report'))

    for name, injection in [('CPSR-F-loss', 'cpsr'), ('active-context-loss', 'active'),
                             ('work-budget-exhaustion', 'budget')]:
        m = Machine(base, extension, elf)
        def inject(machine, address, what=injection):
            if address != elf.address('owner_terminal_guard'):
                return
            machine.injected = True
            if what == 'cpsr':
                machine.u.reg_write(UC_ARM_REG_CPSR, machine.u.reg_read(UC_ARM_REG_CPSR) & ~0x40)
            elif what == 'active':
                machine.put(machine.context+32, 0)
            else:
                machine.put(machine.context+28, 0)
            machine.event('modeled_adversarial_state_change', model=what)
        m.inject = inject
        m.run()
        require(m.injected and m.calls == [[3, 0], [4, 0xfffffffe], [3, m.cookie]], 'Real guard did not refuse')
        require(not [e for e in m.mmio if int(e['address'], 16) in LANE_MMIO], 'IO after initial guard refusal')
        require(m.lane_report()['callback_result'] == 0xffffffff, 'Guard callback result lost')
        cases.append(m.result(f'real-guard-{name}', model='Injected corruption; no claimed physical fault catcher'))

    m = Machine(base, extension, elf)
    def lose_mask_after_core(machine, address):
        if address == elf.address('owner_terminal_local_state') and machine.lane_report()['phase'] == 8:
            machine.injected = True
            machine.u.reg_write(UC_ARM_REG_CPSR, machine.u.reg_read(UC_ARM_REG_CPSR) & ~0x40)
            machine.event('modeled_adversarial_state_change', model='F loss after actual core return')
    m.inject = lose_mask_after_core
    m.run()
    require(m.injected and m.calls == [[3, 0], [4, 0xfffffffe], [3, m.cookie]],
            'Post-core mask loss silently repaired into success')
    require(m.lane_report()['phase'] == 8 and m.lane_report()['lanes_completed'] == 18,
            'Core report changed after final local-state refusal')
    cases.append(m.result('post-core-mask-loss-refuses-success-after-real-final-guard',
                          model='Injected CPU-state corruption, no interrupt-delivery model'))

    m = Machine(base, extension, elf)
    def lose_mask_at_final_guard(machine, address):
        if (address == elf.address('owner_terminal_guard') and len(machine.lane_requests) == 18
                and machine.current_lane is None):
            machine.injected = True
            machine.u.reg_write(UC_ARM_REG_CPSR, machine.u.reg_read(UC_ARM_REG_CPSR) & ~0x40)
            machine.event('modeled_adversarial_state_change', model='F loss at actual core final guard')
    m.inject = lose_mask_at_final_guard
    m.run()
    require(m.injected and m.calls == [[3, 0], [4, 0xfffffffe], [3, m.cookie]], 'Final guard loss accepted')
    require(m.lane_report()['phase'] == 7 and m.lane_report()['lanes_completed'] == 18,
            'Final-guard partial report incorrect')
    cases.append(m.result('core-final-guard-mask-loss-retains-eighteen-observations',
                          model='Injected CPU-state corruption, no interrupt-delivery model'))

    m = Machine(base, extension, elf)
    def corrupt_cookie_after_core(machine, address):
        if address == elf.address('owner_terminal_local_state') and machine.lane_report()['phase'] == 8:
            machine.injected = True
            machine.put(machine.context+20, 0xdead1234)
            machine.event('modeled_adversarial_state_change', model='Saved cookie corruption after core return')
    m.inject = corrupt_cookie_after_core
    m.run()
    require(m.injected and m.calls == [[3, 0]] and m.get(OUTBOX+12) == 0,
            'Identity corruption committed an apparently valid reply')
    cases.append(m.result('post-core-saved-cookie-corruption-no-commit',
                          model='Injected context corruption observed by actual final validation'))

    for when in ('write-before', 'write-after'):
        m = Machine(base, extension, elf)
        address = 0xf0000c00
        before = m.get(address)
        m.interrupt_bus = (when, address)
        m.run()
        require(m.calls == [[3, 0]] and m.get(OUTBOX+12) == 0,
                'Interrupted raw access invented failure publication')
        require(m.get(address) == before if when == 'write-before' else m.get(address) != before,
                'Wrong modeled uncertain-write effect')
        require(bytes(m.u.mem_read(m.report_address, 668)) == bytes(668),
                'Interrupted core unexpectedly published partial report')
        cases.append(m.result(f'raw-MMIO-{when}-interruption-no-fabricated-return',
                              production_error_hook=False, uncertain_effect=when == 'write-after'))
    m = Machine(base, extension, elf)
    m.interrupt_bus = ('read', 0xf0000c00)
    m.run()
    require(m.calls == [[3, 0]] and m.get(OUTBOX+12) == 0, 'Stalled read fabricated a reply')
    cases.append(m.result('raw-MMIO-read-interruption-no-timeout-claim', production_error_hook=False))

    for stage in ('invalidated', 'status-before-cookie', 'cookie-before-park'):
        m = Machine(base, extension, elf)
        def stop(machine, selected=stage):
            writes = [e for e in machine.mmio if e['kind'] == 'write']
            if selected == 'invalidated':
                return any(e['address'] == hx(OUTBOX+12) and e['value'] == hx(0) for e in writes)
            if selected == 'status-before-cookie':
                return sum(e['kind'] == 'modeled_dsb' for e in machine.events) == 2
            return any(e['address'] == hx(OUTBOX+12) and e['value'] == hx(machine.cookie) for e in writes)
        m.stop_at = stop
        m.run()
        require(m.stop_reason == 'requested-prefix', 'Failed to reach requested publication prefix')
        require(m.park not in m.pcs, 'Prefix already parked')
        require(m.get(OUTBOX+12) == (m.cookie if stage == 'cookie-before-park' else 0),
                'Wrong prefix cookie')
        if stage != 'invalidated':
            require(m.get(OUTBOX+16) == 0 and m.lane_report()['lanes_completed'] == 18,
                    'Wrong success publication prefix')
        cases.append(m.result(f'publication-prefix-{stage}',
                              model='Finite execution cut; no physical scheduling/visibility inference'))
    cases.append(helper_cases(base, extension, elf))
    return cases


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base', required=True, type=Path)
    parser.add_argument('--extension', required=True, type=Path)
    parser.add_argument('--elf', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args(argv)
    require(not args.output.exists() and not args.output.is_symlink(), 'Output already exists')
    inputs = [args.base, args.extension, args.elf]
    require(args.output.resolve() not in {p.resolve() for p in inputs}, 'Output aliases an input')
    base = regular(args.base, BASE_SIZE)
    extension = regular(args.extension, 0x20000)
    elf_data = regular(args.elf, 0x100000)
    require(len(base) == BASE_SIZE and sha(base) == BASE_SHA, 'Unsupported combined base')
    require(sha(extension) == EXTENSION_SHA, 'Unsupported resident extension')
    require(sha(elf_data) == ELF_SHA, 'Unsupported resident ELF')
    elf = Elf(elf_data)
    audit = static_audit(elf, extension)
    cases = check(base, extension, elf)
    proof = {'status': 'PASS_OFFLINE_MODELS_NOT_HARDWARE', 'case_count': len(cases),
             'inputs': {str(path): {'bytes': len(data), 'sha256': sha(data)}
                        for path, data in zip(inputs, (base, extension, elf_data))},
             'verifier_sha256': sha(Path(__file__).read_bytes()),
             'versions': {'python': sys.version, 'unicorn': unicorn.__version__,
                          'capstone': capstone.__version__},
             'instruction_cap_per_run': MAX_INSTRUCTIONS, 'static_audit': audit, 'cases': cases,
             'scope': ['Actual linked resident/core/helpers and original command3/full IRQ instructions.',
                       'RAM/MMIO are explicit synthetic memory; external request clears are fixture actions.',
                       'DSB decoded with zero operand then recorded/skipped, not a bus/coherence proof.',
                       'No automatic APROC pending/source ACK to host request-clear relationship.',
                       'No interrupt delivery/reset/abort recovery, physical deadlines or fault catchability claim.',
                       'No host/APROC tail visibility, physical drain, safe hold, RAM reuse, audio or unmute proof.']}
    with args.output.open('x', encoding='utf-8') as stream:
        json.dump(proof, stream, indent=2)
        stream.write('\n')
    print(f'PASS: {len(cases)} terminal resident cases; output SHA-256 {sha(args.output.read_bytes())}')


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, unicorn.UcError) as error:
        print(f'FAIL: {error}', file=sys.stderr)
        sys.exit(1)
