#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the offline resident extension into a new output directory.

Requires clang with ARM ELF output and GNU ARM ld (or an equivalent command
adapter). No proprietary payload, hardware access or image patching occurs.
The complete deterministic 128-KiB staging binary has zero data/gap/stack.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess

HERE = Path(__file__).resolve().parent
BASE, END = 0x01800000, 0x01820000


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def inspect_elf(data):
    require(len(data) >= 52, 'Truncated ELF header')
    require(data[:7] == b'\x7fELF\x01\x01\x01', 'Expected little-endian ELF32')
    h = struct.unpack_from('<16sHHIIIIIHHHHHH', data)
    require(h[1] == 2 and h[2] == 40 and h[4] == BASE, 'Wrong executable/architecture/entry')
    require(h[8] == 52 and h[9] == 32 and h[11] == 40, 'Unexpected ELF header geometry')
    phoff, shoff, phnum, shnum, names_index = h[5], h[6], h[10], h[12], h[13]
    require(phnum == 2 and shnum > 0, 'Unexpected segment/section count')
    require(phoff+phnum*32 <= len(data) and shoff+shnum*40 <= len(data), 'Truncated ELF')
    raw = [struct.unpack_from('<10I', data, shoff+i*40) for i in range(shnum)]
    require(names_index < len(raw), 'Invalid section-name table')
    names = data[raw[names_index][4]:raw[names_index][4]+raw[names_index][5]]
    def string(table, offset):
        require(offset < len(table), 'Bad string offset')
        stop = table.find(b'\0', offset)
        require(stop >= 0, 'Unterminated ELF string')
        return table[offset:stop].decode('ascii')
    sections, symbols = [], []
    allowed = {'', '.text', '.rodata', '.owner_context', '.owner_report', '.owner_stack',
               '.ARM.attributes', '.symtab', '.strtab', '.shstrtab'}
    seen = set()
    for s in raw:
        name = string(names, s[0])
        require(name in allowed, 'Unexpected section: '+name)
        require(name not in seen, 'Duplicate section: '+name)
        seen.add(name)
        require(s[1] not in (4, 9), 'Residual ELF relocations')
        require(s[1] == 8 or s[4]+s[5] <= len(data), 'Truncated section')
        sections.append({'name': name, 'type': s[1], 'flags': s[2], 'address': s[3],
                         'file_offset': s[4], 'bytes': s[5], 'alignment': s[8]})
        if s[2] & 2:
            require(BASE <= s[3] and s[3]+s[5] <= END, 'Allocated section outside extension')
            require(name in ('.text', '.rodata', '.owner_context', '.owner_report', '.owner_stack'),
                    'Unsupported allocated section')
        if s[1] == 2:
            require(s[9] == 16 and s[5] % 16 == 0 and s[6] < len(raw), 'Invalid symbol table')
            strings_header = raw[s[6]]
            strings = data[strings_header[4]:strings_header[4]+strings_header[5]]
            for offset in range(s[4], s[4]+s[5], 16):
                nm, value, size, info, other, index = struct.unpack_from('<IIIBBH', data, offset)
                name = string(strings, nm)
                if not name:
                    continue
                require(index != 0, 'Undefined symbol: '+name)
                symbols.append({'name': name, 'address': value, 'bytes': size,
                                'type': info & 15, 'binding': info >> 4, 'section_index': index})
    require(seen == allowed, 'Missing required section')
    by_section = {s['name']: s for s in sections}
    expected = {'.text': (1, 6, BASE, None), '.rodata': (1, 2, None, None),
                '.owner_context': (8, 3, BASE+0x10000, 48),
                '.owner_report': (8, 3, BASE+0x10100, 668),
                '.owner_stack': (8, 3, BASE+0x1e000, 8192),
                '.ARM.attributes': (0x70000003, 0, 0, None),
                '.symtab': (2, 0, 0, None), '.strtab': (3, 0, 0, None),
                '.shstrtab': (3, 0, 0, None), '': (0, 0, 0, 0)}
    for name, (kind, flags, address, size) in expected.items():
        s = by_section[name]
        require(s['type'] == kind and s['flags'] == flags, 'Wrong section type/flags: '+name)
        require(address is None or s['address'] == address, 'Wrong section address: '+name)
        require(size is None or s['bytes'] == size, 'Wrong section size: '+name)
    text, rodata = by_section['.text'], by_section['.rodata']
    require(text['bytes'] > 0 and text['address']+text['bytes'] <= rodata['address']
            and rodata['address']+rodata['bytes'] <= BASE+0x10000 and rodata['bytes'] > 0,
            'Code/rodata layout outside fixed region or overlapping')
    by_name = {s['name']: s for s in symbols}
    for name, address, size in [('owner_terminal_entry', BASE, None),
                               ('owner_terminal_context', 0x01810000, 48),
                               ('owner_terminal_report', 0x01810100, 668),
                               ('__owner_stack_bottom', 0x0181e000, None),
                               ('__owner_stack_top', END, None),
                               ('owner_factory_mailbox_write', 0x270, None)]:
        require(name in by_name and by_name[name]['address'] == address, 'Wrong symbol: '+name)
        require(size is None or by_name[name]['bytes'] == size, 'Wrong symbol ABI size: '+name)
    for name in ('owner_terminal_park', 'owner_terminal_park_loop', 'owner_terminal_main',
                 'owner_terminal_ops', 'owner_aproc_stop_lane_requests',
                 '__aeabi_memclr8', '__aeabi_memcpy4'):
        require(name in by_name and BASE <= by_name[name]['address'] < BASE+0x10000,
                'Missing owned implementation: '+name)
    image, segments, written = bytearray(END-BASE), [], []
    for index in range(phnum):
        kind, offset, va, pa, filesz, memsz, flags, align = struct.unpack_from('<8I', data, phoff+index*32)
        require(kind == 1, 'Unexpected non-load program header')
        require(flags in (5, 6) and va == pa and BASE <= va and va+memsz <= END and filesz <= memsz,
                'Invalid load segment')
        require(offset+filesz <= len(data), 'Truncated load segment')
        require(all(va+memsz <= a or va >= b for a, b in written), 'Overlapping load segments')
        written.append((va, va+memsz))
        image[va-BASE:va-BASE+filesz] = data[offset:offset+filesz]
        segments.append({'address': va, 'file_offset': offset, 'file_bytes': filesz,
                         'memory_bytes': memsz, 'flags': flags, 'alignment': align})
    code, mutable = segments
    require(code['address'] == BASE and code['flags'] == 5 and
            0 < code['file_bytes'] == code['memory_bytes'] <= 0x10000,
            'Expected RX file-backed code segment at entry')
    require(mutable['address'] == BASE+0x10000 and mutable['flags'] == 6 and
            mutable['file_bytes'] == 0 and mutable['memory_bytes'] == 0x10000,
            'Expected zero-initialized RW segment covering context/report/stack')
    require(rodata['address']+rodata['bytes'] == BASE+code['file_bytes'],
            'Unclassified file-backed code bytes')
    for s in (text, rodata):
        require(code['address'] <= s['address'] and
                s['address']+s['bytes'] <= code['address']+code['file_bytes'] and
                s['file_offset'] == code['file_offset']+s['address']-code['address'] and
                s['file_offset']+s['bytes'] <= code['file_offset']+code['file_bytes'],
                'File-backed section not contained in corresponding code segment')
    for name in ('.owner_context', '.owner_report', '.owner_stack'):
        s = by_section[name]
        require(mutable['address'] <= s['address'] and
                s['address']+s['bytes'] <= mutable['address']+mutable['memory_bytes'],
                'Mutable section outside its RW segment')
    require(not any(image[0x10000:]), 'Mutable/gap/stack staging is not zero')
    return bytes(image), sections, symbols, segments


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True, type=Path, help='New output directory; never overwritten')
    parser.add_argument('--cc', default='clang', help='Clang executable')
    parser.add_argument('--ld', default='arm-linux-gnueabi-ld', help='GNU ARM ELF linker executable')
    args = parser.parse_args()
    require(not args.output.is_symlink(), 'Output path is a symlink')
    out = args.output.resolve()
    require(not out.exists(), 'Output directory already exists')
    out.mkdir(parents=True)
    commands = []
    def run(command):
        result = subprocess.run(command, capture_output=True, text=True, timeout=120)
        commands.append({'argv': command, 'returncode': result.returncode,
                         'stdout': result.stdout, 'stderr': result.stderr})
        if result.returncode:
            (out/'build-failure.json').write_text(json.dumps(commands, indent=2)+'\n')
            raise ValueError('Build command failed: '+str(command)+'\n'+result.stderr)
        return result.stdout.strip()
    compiler, linker = run([args.cc, '--version']), run([args.ld, '--version'])
    common = ['--target=armv6-none-eabi', '-marm', '-mfloat-abi=soft', '-ffreestanding',
              '-fno-builtin', '-fno-stack-protector', '-fno-common', '-fno-unwind-tables',
              '-fno-asynchronous-unwind-tables', '-ffunction-sections', '-fdata-sections',
              '-O2', '-Wall', '-Wextra', '-Werror']
    sources = [HERE/'entry.S', HERE/'runtime.S', HERE/'terminal.c', HERE.parent/'aproc_lane_stop.c']
    objects = []
    for source in sources:
        obj = out/(source.stem+'.o')
        extra = ['-std=c99', '-fstack-usage'] if source.suffix == '.c' else []
        run([args.cc]+common+extra+['-c', str(source), '-o', str(obj)])
        objects.append(str(obj))
    elf, map_file = out/'terminal.elf', out/'terminal.map'
    run([args.ld, '--fatal-warnings', '--orphan-handling=error', '--no-undefined',
         '-T', str(HERE/'terminal.ld'), '-Map', str(map_file), '-o', str(elf)]+objects)
    image, sections, symbols, segments = inspect_elf(elf.read_bytes())
    (out/'terminal.bin').write_bytes(image)
    (out/'sections.json').write_text(json.dumps(sections, indent=2)+'\n')
    (out/'symbols.json').write_text(json.dumps(symbols, indent=2)+'\n')
    source_inputs = sources+[HERE/'terminal.h', HERE/'terminal.ld', HERE/'build.py',
                             HERE.parent/'aproc_lane_stop.h']
    manifest = {'status': 'BUILT_OFFLINE_NOT_EXECUTION_VERIFIED', 'compiler': compiler, 'linker': linker,
                'entry': BASE, 'staging_bytes': len(image), 'staging_sha256': sha(image),
                'elf_sha256': sha(elf.read_bytes()), 'load_segments': segments,
                'sources': [{'name': str(p.relative_to(HERE.parent)), 'sha256': sha(p.read_bytes())}
                            for p in source_inputs], 'commands': commands,
                'zero_initialized_data_gap_stack': True, 'hardware_tested': False,
                'physical_deadline_or_bus_timeout': False, 'RAM_report_host_visibility_proven': False,
                'context_bytes': 48, 'report_bytes': 668, 'stack_bytes': 8192,
                'factory_helper': {'address': 0x270, 'bytes': 36,
                    'sha256': '70258c90708ab674c516dd4a7e918f6e1bf2e0cf11622484adc845235bc4c2b3',
                    'literal_address': 0x2b8, 'literal_value': 0xf0008000}}
    (out/'build.json').write_text(json.dumps(manifest, indent=2)+'\n')
    print(json.dumps({'status': manifest['status'], 'bytes': len(image), 'sha256': sha(image)}))


if __name__ == '__main__':
    main()
