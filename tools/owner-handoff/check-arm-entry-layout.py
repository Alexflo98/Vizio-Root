"""Check compiled ARM entry mappings and writes with Unicorn.

CPU setup and the MMU transition are stubbed. This tests the actual assembly's
address arithmetic, page tables, log handoff and BSS clearing, not SoC hardware.
"""
import argparse
from pathlib import Path
import struct
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_WRITE
from unicorn.arm_const import *

p = argparse.ArgumentParser()
p.add_argument("image", type=Path)
p.add_argument("symbols", type=Path)
p.add_argument("--phys-offset", type=lambda x: int(x, 0), required=True)
p.add_argument("--text-offset", type=lambda x: int(x, 0), required=True)
args = p.parse_args()
physical, text_offset = args.phys_offset, args.text_offset
virtual, log, dtb = 0xc0000000, 0x22190000, 0x18000000
offset = virtual - physical
entry_phys, entry_virt = physical + text_offset, virtual + text_offset
pgd_phys = entry_phys - 0x4000
syms = {parts[2]: int(parts[0], 16)
        for line in args.symbols.read_text().splitlines()
        if len(parts := line.split()) == 3}
image = args.image.read_bytes()
assert syms['_text'] == entry_virt
assert syms['swapper_pg_dir'] - offset == pgd_phys
assert entry_phys == 0x01008000, 'This diagnostic must stay above protected stock text'
assert syms['_end'] - offset < 0x01800000, 'Kernel exceeds the validated output area'
regs = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
        UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
        UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
        UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC]

for enabled in (False, True):
    u = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    for addr, size in [(physical, 0x2000000), (virtual, 0x2000000),
                       (log, 65536), (log + offset, 65536), (dtb, 4096)]:
        u.mem_map(addr, size)
    u.mem_write(entry_phys, image)
    u.mem_write(entry_virt, image)
    u.mem_write(dtb, b'\xd0\x0d\xfe\xed' + bytes(60))
    u.reg_write(UC_ARM_REG_CPSR, 0x1d3)
    for reg, value in [(UC_ARM_REG_R1, 0xffffffff), (UC_ARM_REG_R2, dtb),
                       (UC_ARM_REG_R3, log),
                       (UC_ARM_REG_R12, 0x4f574e52 if enabled else 0)]:
        u.reg_write(reg, value)
    phases, stopped, writes = [], [], []
    mode = {'mapped': False}

    def step(u, pc, size, data):
        if pc in (syms['__enable_mmu'] - offset, syms['start_kernel']):
            stopped.append(pc)
            u.emu_stop()
            return
        if pc in {syms[n] - offset for n in
                  ['__hyp_stub_install', '__fixup_smp', '__fixup_pv_table'] if n in syms}:
            u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))
            return
        if pc in {syms[n] - offset for n in ['__v7_setup', '__v7_ca53mp_setup']}:
            u.reg_write(UC_ARM_REG_R0, 0x10c5383d)
            u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))
            return
        assert pc != syms.get('__error_p', 0) - offset, 'CPU lookup failed'
        word = struct.unpack('<I', u.mem_read(pc, 4))[0]
        kind = word & 0x0fff0fff
        if kind in (0x0e100f10, 0x0e110f10):
            value = (0x410fd032 if kind == 0x0e100f10 else
                     (0x10c5383d if mode['mapped'] else 0x10c52838))
            u.reg_write(regs[(word >> 12) & 15], value)
            u.reg_write(UC_ARM_REG_PC, pc + 4)

    def written(u, access, addr, size, value, data):
        actual_phys = addr - offset if mode['mapped'] else addr
        assert actual_phys >= 0x01000000, ('Write into protected low RAM', hex(addr))
        assert (pgd_phys <= actual_phys and actual_phys + size <= syms['_end'] - offset or
                log <= actual_phys and actual_phys + size <= log + 65536), hex(addr)
        writes.append(actual_phys)
        if addr in (log + 4, log + offset + 4):
            phases.append(value)

    u.hook_add(UC_HOOK_CODE, step)
    u.hook_add(UC_HOOK_MEM_WRITE, written)
    u.emu_start(entry_phys, physical + 0x2000000, count=300000)
    assert stopped == [syms['__enable_mmu'] - offset]
    assert phases == ([30, 31, 32, 33, 34] if enabled else [])
    assert u.reg_read(UC_ARM_REG_R8) == pgd_phys
    assert u.reg_read(UC_ARM_REG_R1) == 0xffffffff
    assert u.reg_read(UC_ARM_REG_R2) == dtb
    assert u.reg_read(UC_ARM_REG_R9) == 0x410fd032
    pgd = struct.unpack('<4096I', u.mem_read(pgd_phys, 16384))
    # Validate every linear-map section up to the linked kernel's end.
    for index in range(virtual >> 20, ((syms['_end'] - 1) >> 20) + 1):
        expected = physical + ((index - (virtual >> 20)) << 20)
        assert pgd[index] & 0xfff00003 == expected | 2, (hex(index), hex(pgd[index]))
    log_entry = pgd[(log + offset) >> 20]
    if enabled:
        assert log_entry & 0xfff00000 == log & 0xfff00000
        assert log_entry & 0xfffff == pgd[virtual >> 20] & 0xfffff
    else:
        assert log_entry == 0
    variable = syms['owner_early_log_phys']
    u.mem_write(variable, bytes(u.mem_read(variable - offset, 4)))
    mode['mapped'] = True
    stopped.clear()
    u.emu_start(syms['__mmap_switched'], syms['start_kernel'] + 4, count=1000000)
    assert stopped == [syms['start_kernel']]
    assert phases == ([30, 31, 32, 33, 34, 35] if enabled else [])
    assert struct.unpack('<I', u.mem_read(variable, 4))[0] == (log if enabled else 0)
    print(f'PASS phys_offset={physical:#x} text_offset={text_offset:#x} trace={enabled}: '
          f'entry, complete linear mapping, PGD={pgd_phys:#x}, BSS and {len(writes)} '
          'bounded writes; no writes below 16 MiB')
print('CPU setup, fixups and MMU effects were stubbed; hardware boot is still required.')
