#!/usr/bin/env python3
"""Generate private, narrowly selected USB module compatibility data offline.

Only the exact archived candidate and stock symbol map are accepted. The public
arm_veneers parser is used read-only: no transform/serialize or input rewrite.
Decoding the signature trailer is not signature verification. Generated vendor
bytes belong in a private include, never in the public descriptor header. This
does not authenticate a whole live module or perform any live kernel operation.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'owner-modules'))
from arm_veneers import Elf, REL, require, unsigned_payload

CANDIDATE_SHA256 = '269ce90cdcaa276d7faa9837cdacc44550e73c5af4ca8ab2887916220138df0d'
STOCK_SHA256 = '39d4a7711bf635e874ece81a08947e986f126afea898f3b10436dfd7dc2fd3ec'
PLAN_SHA256 = 'b9030abd66725bbcf81b79efcbd2a30c5b0510175f480d1fdbf1fbfa412e1d25'
STOCK = 0xffffffff
SECTIONS = (
    ('.text', 43384, 4, 1), ('.text.unlikely', 212, 4, 1),
    ('.exit.text', 184, 4, 1), ('.rodata', 1229, 4, 0),
    ('.rodata.str1.1', 12881, 1, 0), ('.data', 576, 4, 0),
    ('.bss', 1024, 8, 0), ('.gnu.linkonce.this_module', 344, 4, 0),
    ('.note.gnu.build-id', 36, 4, 0),
)
ANCHORS = (
    'MUC_hcd_probe', 'MUCUST_GetControllerNum', 'MUCUST_GetPlatformDev',
    'MUC_aLinuxController', 'pUSBmacIoMap', '__this_module',
    'MUC_hcd_remove', 'MUC_hcd_suspend', 'MUC_hcd_resume',
)
ROWS = (
    ('MUC_hcd_probe', '.text', 0x1468, 1652, 33,
     'd4c924258c9d3e74948bb61286361599b9545166a9accee0603b77b708430c69'),
    ('MUCUST_GetControllerNum', '.text', 0x1e04, 8, 0,
     'caf9ecb434891f282b7fc815074a1d9d7cd42be55b9e16925d76c0b5e9fb1c13'),
    ('MUCUST_GetPlatformDev', '.text', 0x1e28, 20, 1,
     'a1c3c0035cb3ad8e33d1665e1c8be7e3f99c976ec079da194a49474effcd8035'),
    ('hc_driver_initial_static_fields', '.data', 0, 172, 12,
     'bb533b6af31b32aa79c7845df26a1fc8d9eeb76370c0af3236e9bc08bb895f5a'),
)
FIELDS = ((0xc0, 'MUC_hcd_probe'), (0xc4, 'MUC_hcd_remove'),
          (0xcc, 'MUC_hcd_suspend'), (0xd0, 'MUC_hcd_resume'),
          (0xd4, ''), (0xdc, '__this_module'))


def digest(data):
    return hashlib.sha256(data).hexdigest()


def bounded_read(path, maximum):
    with Path(path).open('rb') as stream:
        data = stream.read(maximum + 1)
    require(len(data) <= maximum, 'Input exceeds bound: ' + str(path))
    return data


def build_profile(candidate, stock_symbols):
    """Return serializable selected data after immutable input hash gates."""
    require(digest(candidate) == CANDIDATE_SHA256, 'Candidate SHA256 mismatch')
    require(digest(stock_symbols) == STOCK_SHA256, 'Stock symbol-map SHA256 mismatch')
    # explicitly_strip=True only exposes the signed file's ELF prefix in memory.
    # No transformed/stripped module file is produced or executed.
    payload, signature = unsigned_payload(candidate, explicitly_strip=True)
    elf = Elf(payload)
    stock = {}
    for line in stock_symbols.decode('ascii').splitlines():
        fields = line.split()
        require(len(fields) == 3 and re.fullmatch('[0-9a-f]{8}', fields[0]) and
                len(fields[1]) == 1, 'Malformed stock symbol record')
        stock.setdefault(fields[2], []).append(int(fields[0], 16))
    section_map, sections = {}, []
    for i, (name, size, alignment, executable) in enumerate(SECTIONS):
        require(name in elf.byname, 'Missing retained section: ' + name)
        index = elf.byname[name]
        h = elf.headers[index]
        require(h[5] == size and h[8] == alignment and bool(h[2] & 4) == bool(executable)
                and h[2] & 2, 'Retained section shape changed: ' + name)
        section_map[index] = i
        sections.append(dict(name=name, size=size, alignment=alignment, executable=executable))
    names = {}
    for i in range(len(elf.symbols)):
        name = elf.symbol_name(i)
        if name:
            names.setdefault(name, []).append(i)

    def unique(name):
        require(len(names.get(name, [])) == 1, 'Missing/ambiguous candidate symbol: ' + name)
        return names[name][0]

    needed = {unique(name) for name in ANCHORS}
    relocations = {}
    for ri, h in enumerate(elf.headers):
        if h[1] != 9:
            continue
        require(h[7] not in relocations, 'Multiple relocation tables for section')
        entries = list(REL.iter_unpack(elf.parts[ri]))
        require(len({at for at, info in entries}) == len(entries), 'Duplicate relocation word')
        relocations[h[7]] = entries
    rows = []
    for label, name, offset, size, count, pin in ROWS:
        index = elf.byname[name]
        require(offset % 4 == 0 and size % 4 == 0 and
                offset + size <= elf.headers[index][5], 'Row outside retained section')
        raw = bytes(elf.parts[index][offset:offset + size])
        require(digest(raw) == pin, 'Selected row changed: ' + label)
        if label in ANCHORS:
            sym = elf.symbols[unique(label)]
            require((sym[5], sym[1], sym[2]) == (index, offset, size), 'Row symbol shape changed')
        entries = []
        for at, info in relocations.get(index, []):
            if not offset <= at < offset + size:
                continue
            kind, target = info & 255, info >> 8
            require(at % 4 == 0 and at + 4 <= offset + size and kind in (2, 28),
                    'Unsupported selected relocation')
            word = struct.unpack_from('<I', raw, at - offset)[0]
            if kind == 28:
                require(word >> 24 == 0xeb, 'Expected ARM-state unconditional BL')
            needed.add(target)
            entries.append(dict(offset=at - offset, type=kind, symbol=target))
        entries.sort(key=lambda r: r['offset'])
        require(len(entries) == count, 'Selected row relocation count changed')
        rows.append(dict(label=label, section=section_map[index], offset=offset,
                         size=size, bytes=raw.hex(), relocs=entries))
    fields = []
    data_index = elf.byname['.data']
    for offset, expected_name in FIELDS:
        entries = [(at, info) for at, info in relocations[data_index] if at == offset]
        require(len(entries) == 1 and entries[0][1] & 255 == 2, 'Platform field relocation changed')
        target = entries[0][1] >> 8
        require(elf.symbol_name(target) == expected_name, 'Platform field target changed')
        addend = struct.unpack_from('<I', elf.parts[data_index], offset)[0]
        require(addend == (0x29e if not expected_name else 0), 'Platform field addend changed')
        if not expected_name:
            require(elf.symbols[target][5] == elf.byname['.rodata'], 'Driver name section changed')
        needed.add(target)
        fields.append(dict(offset=offset, symbol=target, addend=addend))

    def symbol_record(index):
        name = elf.symbol_name(index)
        _, value, size, info, other, section = elf.symbols[index]
        require(other == 0, 'Unsupported symbol visibility')
        if name:
            require(re.fullmatch('[A-Za-z_][A-Za-z0-9_.$]*', name) and
                    len(names[name]) == 1, 'Ambiguous/unsupported symbol name: ' + name)
        if section == 0:
            require(name and info >> 4 == 1 and value == 0 and len(stock.get(name, [])) == 1,
                    'Missing/ambiguous stock target: ' + name)
            return dict(name=name, section=STOCK, value=stock[name][0])
        require(section in section_map, 'Target outside selected retained sections')
        require(value < elf.headers[section][5] and size <= elf.headers[section][5] - value,
                'Symbol outside retained extent')
        if not name:
            require(info & 15 == 3 and value == 0 and size == 0, 'Not an unnamed section-base symbol')
        return dict(name='mtk_hcd:' + name if name else None,
                    section=section_map[section], value=value)

    records = {i: symbol_record(i) for i in needed}
    order = [unique(name) for name in ANCHORS]
    order += sorted(needed - set(order), key=lambda i: (
        records[i]['name'] or '', records[i]['section'], records[i]['value']))
    require(len(order) == 38, 'Selected symbol count changed')
    remap = {old: new for new, old in enumerate(order)}
    symbols = [records[i] for i in order]
    for row in rows:
        for reloc in row['relocs']:
            reloc['symbol'] = remap[reloc['symbol']]
    for field in fields:
        field['symbol'] = remap[field['symbol']]
    note = bytes(elf.parts[elf.byname['.note.gnu.build-id']])
    require(len(note) == 36 and note[:16] == struct.pack('<III', 4, 20, 3) + b'GNU\0',
            'Unexpected build-ID note structure')
    driver_name = bytes(elf.parts[elf.byname['.rodata']][0x29e:0x29e + 10])
    require(driver_name == b'MtkUsbHcd\0', 'Driver-name bytes changed')
    require(sum(r['size'] for r in rows) == 1852 and sum(len(r['relocs']) for r in rows) == 46,
            'Selected totals changed')
    require(symbols[5] == dict(name='mtk_hcd:__this_module', section=7, value=0),
            'Pinned module anchor changed')
    return dict(schema='mg186-usb-module-generated-data-v1',
                candidate_sha256=CANDIDATE_SHA256, stock_sha256=STOCK_SHA256,
                unsigned_payload_sha256=digest(payload), signature_structure_only=signature,
                sections=sections, symbols=symbols, rows=rows, fields=fields,
                build_id=note.hex(), driver_name=driver_name.hex())


def cross_check_plan(profile, raw_plan):
    """Require exact frozen rows, relocations, section descriptors and note."""
    require(digest(raw_plan) == PLAN_SHA256, 'Frozen plan SHA256 mismatch')
    plan = json.loads(raw_plan)
    require(plan['selected_profile_totals'] == dict(bytes=1852, relocations=46), 'Plan totals differ')
    require(len(plan['minimum_selected_profile']) == 4, 'Plan row count differs')
    planned_sections = {s['name']: s for s in plan['candidate_alloc_sections']}
    for section in profile['sections']:
        old = planned_sections[section['name']]
        require((section['size'], section['alignment'], section['executable']) ==
                (old['candidate_bytes'], old['alignment'], int(bool(old['flags'] & 4))),
                'Plan section differs')
    for row, old in zip(profile['rows'], plan['minimum_selected_profile']):
        require((row['label'], profile['sections'][row['section']]['name'], row['offset'],
                 row['size'], row['bytes']) ==
                (old['label'], old['section'], old['offset'], old['bytes'], old['raw_hex']),
                'Plan selected row differs')
        require(len(row['relocs']) == len(old['relocations']), 'Plan reloc count differs')
        for reloc, previous in zip(row['relocs'], old['relocations']):
            sym = profile['symbols'][reloc['symbol']]
            word = struct.unpack_from('<I', bytes.fromhex(row['bytes']), reloc['offset'])[0]
            section = '' if sym['section'] == STOCK else profile['sections'][sym['section']]['name']
            name = (sym['name'] or '').removeprefix('mtk_hcd:')
            value = 0 if sym['section'] == STOCK else sym['value']
            require((reloc['offset'], reloc['type'], name, section, value, hex(word)) ==
                    (previous['offset'], previous['type'], previous['symbol'], previous['symbol_section'],
                     previous['symbol_offset'], previous['raw_word']), 'Plan relocation differs')
    require(profile['build_id'] == plan['note']['raw_hex'], 'Plan note differs')


def render(profile):
    lines = ['/* Generated by generate_usb_module_profile.py; PRIVATE vendor data. */',
             '/* Candidate SHA256: ' + CANDIDATE_SHA256 + ' */',
             '/* Stock symbols SHA256: ' + STOCK_SHA256 + ' */',
             '#ifndef OWNER_USB_GENERATED_MODULE_PROFILE_DATA',
             '#define OWNER_USB_GENERATED_MODULE_PROFILE_DATA',
             '#include "usb_module_profile_data.h"', '']

    def byte_array(name, raw):
        lines.append('static const uint8_t ' + name + '[' + str(len(raw)) + '] = {')
        for at in range(0, len(raw), 16):
            lines.append('    ' + ', '.join('0x%02x' % b for b in raw[at:at+16]) + ',')
        lines.extend(['};', ''])

    lines.append('static const struct owner_usb_profile_section owner_usb_profile_sections[OWNER_USB_PROFILE_SECTION_COUNT] = {')
    for s in profile['sections']:
        lines.append('    {%s, %uu, %uu, %uu},' % (json.dumps(s['name']), s['size'], s['alignment'], s['executable']))
    lines.extend(['};', '', 'static const struct owner_usb_profile_symbol owner_usb_profile_symbols[OWNER_USB_PROFILE_SYMBOL_COUNT] = {'])
    for s in profile['symbols']:
        lines.append('    {%s, 0x%xu, 0x%xu},' % (json.dumps(s['name']) if s['name'] else '0', s['section'], s['value']))
    lines.extend(['};', ''])
    for i, row in enumerate(profile['rows']):
        byte_array('owner_usb_profile_row_%d_bytes' % i, bytes.fromhex(row['bytes']))
        if row['relocs']:
            lines.append('static const struct owner_usb_profile_reloc owner_usb_profile_row_%d_relocs[%d] = {' % (i, len(row['relocs'])))
            for r in row['relocs']:
                lines.append('    {%uu, %uu, %uu},' % (r['offset'], r['type'], r['symbol']))
            lines.extend(['};', ''])
    lines.append('static const struct owner_usb_profile_row owner_usb_profile_rows[OWNER_USB_PROFILE_ROW_COUNT] = {')
    for i, r in enumerate(profile['rows']):
        lines.append('    {%uu, 0x%xu, %uu, %uu, owner_usb_profile_row_%d_bytes, %s},' %
                     (r['section'], r['offset'], r['size'], len(r['relocs']), i,
                      'owner_usb_profile_row_%d_relocs' % i if r['relocs'] else '0'))
    lines.extend(['};', '', 'static const struct owner_usb_profile_field owner_usb_profile_fields[OWNER_USB_PROFILE_FIELD_COUNT] = {'])
    for f in profile['fields']:
        lines.append('    {0x%xu, %uu, 0x%xu},' % (f['offset'], f['symbol'], f['addend']))
    lines.extend(['};', ''])
    byte_array('owner_usb_profile_build_id', bytes.fromhex(profile['build_id']))
    byte_array('owner_usb_profile_driver_name', bytes.fromhex(profile['driver_name']))
    lines.extend(['#endif', ''])
    return '\n'.join(lines).encode('ascii')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('stock_symbols', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--plan', type=Path, help='Also cross-check the exact frozen private profile plan')
    args = parser.parse_args()
    inputs = [args.candidate, args.stock_symbols] + ([args.plan] if args.plan else [])
    require(all(args.output.resolve() != p.resolve() for p in inputs), 'Input overwrite forbidden')
    require(not args.output.exists(), 'Output already exists')
    profile = build_profile(bounded_read(args.candidate, 8*1024*1024),
                            bounded_read(args.stock_symbols, 2*1024*1024))
    if args.plan:
        cross_check_plan(profile, bounded_read(args.plan, 256*1024))
    output = render(profile)
    with args.output.open('xb') as stream:
        stream.write(output)
    print(json.dumps(dict(output_sha256=digest(output), output_bytes=len(output),
                         sections=len(profile['sections']), symbols=len(profile['symbols']),
                         rows=len(profile['rows']), raw_bytes=sum(r['size'] for r in profile['rows']),
                         relocations=sum(len(r['relocs']) for r in profile['rows']),
                         fields=len(profile['fields']), frozen_plan_checked=bool(args.plan)), sort_keys=True))


if __name__ == '__main__':
    main()
