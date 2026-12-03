#!/usr/bin/env python3
"""Generate private, narrowly selected audio metadata module compatibility data offline.

Only the exact archived candidate and stock symbol map are accepted. The public
arm_veneers parser is used read-only: no transform/serialize or input rewrite.
Decoding the signature trailer is not signature verification. Generated vendor
bytes belong in a private include, never in the public descriptor header. This
does not authenticate a whole live module or perform any live kernel operation.
"""
import argparse
import hashlib
import json
import os
import stat
from pathlib import Path
import re
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'owner-modules'))
from arm_veneers import Elf, REL, require, unsigned_payload

CANDIDATE_SHA256 = '6b957cdc00c1830879b99fbafc554e2cd4b91bf756759d0d7f9b3532fff12047'
STOCK_SHA256 = '39d4a7711bf635e874ece81a08947e986f126afea898f3b10436dfd7dc2fd3ec'
STOCK = 0xffffffff
SECTIONS = (('.text', 5008580, 4096, 1),
 ('.rodata.str1.1', 635301, 1, 0),
 ('.data', 4427608, 16, 0),
 ('.bss', 895184, 8, 0),
 ('.gnu.linkonce.this_module', 344, 4, 0),
 ('.note.gnu.build-id', 36, 4, 0))
ANCHORS = ('__this_module',
 '_u4DspMemBufAddr',
 '_u4DspMemBufSize',
 '_gu4AprocMemMap',
 '_u4DspCmptBuf',
 'FBM_GetPoolInfo',
 'u4GetDspWorkBufNonInit',
 'u4GetDspWorkBuf',
 'u4GetAprocMemoryMap',
 'vAprocMemInit')
ROWS = (('FBM_GetPoolInfo',
  '.text',
  720576,
  64,
  2,
  '3d96a513bfb2df3703c9d1539022e7ff8cb6f6f80aa0c866b50351cbac73acb0'),
 ('u4GetDspWorkBufNonInit',
  '.text',
  8596,
  16,
  1,
  'edc0cf62b0fd6d9aa5f798957435a61b569f0cc687502bb8cd40a06e5dfc66d9'),
 ('u4GetDspWorkBuf',
  '.text',
  8628,
  296,
  27,
  '7c595a93d7bd1289df0d170d4990e2140178d649cfd5d922a0cb070192998d1c'),
 ('u4GetAprocMemoryMap',
  '.text',
  8612,
  16,
  1,
  'eff8e8ad0b1372e35f52d7cc1cad9aa928fdba3dcc9bb378fdfb68321a3e7f1f'),
 ('vAprocMemInit',
  '.text',
  116752,
  144,
  8,
  '0f8726b4781c25f94b0c4bffce876287d26e2bf5c167eb6b2dfca3e86a152a31'))


def digest(data):
    return hashlib.sha256(data).hexdigest()


def bounded_read(path, maximum):
    flags = os.O_RDONLY | os.O_NONBLOCK | getattr(os, 'O_NOFOLLOW', 0)
    fd = os.open(path, flags)
    try:
        info = os.fstat(fd)
        require(stat.S_ISREG(info.st_mode) and info.st_size <= maximum,
                'Expected bounded regular input: ' + str(path))
        with os.fdopen(fd, 'rb', closefd=False) as stream:
            data = stream.read(maximum + 1)
        require(len(data) == info.st_size and len(data) <= maximum, 'Input size changed')
        return data
    finally:
        os.close(fd)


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
    row_sections = {elf.byname[row[1]] for row in ROWS}
    for ri, h in enumerate(elf.headers):
        if h[1] != 9 or h[7] not in row_sections:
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
            require(at % 4 == 0 and at + 4 <= offset + size and kind in (2, 28, 29),
                    'Unsupported selected relocation')
            word = struct.unpack_from('<I', raw, at - offset)[0]
            if kind in (28, 29):
                require(word >> 24 == (0xeb if kind == 28 else 0xea), 'Expected ARM-state BL/B')
            needed.add(target)
            entries.append(dict(offset=at - offset, type=kind, symbol=target))
        entries.sort(key=lambda r: r['offset'])
        require(len(entries) == count, 'Selected row relocation count changed')
        rows.append(dict(label=label, section=section_map[index], offset=offset,
                         size=size, bytes=raw.hex(), relocs=entries))

    def symbol_record(index):
        name = elf.symbol_name(index)
        _, value, size, info, other, section = elf.symbols[index]
        # The pinned embedded libgcc definition is STV_HIDDEN, still retained
        # and named in the module's core kallsyms. No hidden undefined target.
        require(other == (2 if name == '__aeabi_uidiv' else 0),
                'Unsupported symbol visibility')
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
        return dict(name='mtk_mod:' + name if name else None,
                    section=section_map[section], value=value)

    records = {i: symbol_record(i) for i in needed}
    order = [unique(name) for name in ANCHORS]
    order += sorted(needed - set(order), key=lambda i: (
        records[i]['name'] or '', records[i]['section'], records[i]['value']))
    require(len(order) == 25, 'Selected symbol count changed')
    remap = {old: new for new, old in enumerate(order)}
    symbols = [records[i] for i in order]
    for row in rows:
        for reloc in row['relocs']:
            reloc['symbol'] = remap[reloc['symbol']]
    note = bytes(elf.parts[elf.byname['.note.gnu.build-id']])
    require(len(note) == 36 and note[:16] == struct.pack('<III', 4, 20, 3) + b'GNU\0',
            'Unexpected build-ID note structure')
    require(sum(r['size'] for r in rows) == 536 and sum(len(r['relocs']) for r in rows) == 39,
            'Selected totals changed')
    require(symbols[0] == dict(name='mtk_mod:__this_module', section=4, value=0),
            'Pinned module anchor changed')
    return dict(schema='mg186-audio-metadata-generated-data-v1',
                candidate_sha256=CANDIDATE_SHA256, stock_sha256=STOCK_SHA256,
                unsigned_payload_sha256=digest(payload), signature_structure_only=signature,
                sections=sections, symbols=symbols, rows=rows, build_id=note.hex())


def render(profile):
    lines = ['/* Generated by generate_audio_metadata_profile.py; PRIVATE vendor data. */',
             '/* Candidate SHA256: ' + CANDIDATE_SHA256 + ' */',
             '/* Stock symbols SHA256: ' + STOCK_SHA256 + ' */',
             '#ifndef OWNER_AUDIO_METADATA_GENERATED_MODULE_PROFILE_DATA',
             '#define OWNER_AUDIO_METADATA_GENERATED_MODULE_PROFILE_DATA',
             '#include "audio_metadata_profile_data.h"', '']

    def byte_array(name, raw):
        lines.append('static const uint8_t ' + name + '[' + str(len(raw)) + '] = {')
        for at in range(0, len(raw), 16):
            lines.append('    ' + ', '.join('0x%02x' % b for b in raw[at:at+16]) + ',')
        lines.extend(['};', ''])

    lines.append('static const struct owner_audio_metadata_profile_section owner_audio_metadata_profile_sections[OWNER_AUDIO_METADATA_PROFILE_SECTION_COUNT] = {')
    for s in profile['sections']:
        lines.append('    {%s, %uu, %uu, %uu},' % (json.dumps(s['name']), s['size'], s['alignment'], s['executable']))
    lines.extend(['};', '', 'static const struct owner_audio_metadata_profile_symbol owner_audio_metadata_profile_symbols[OWNER_AUDIO_METADATA_PROFILE_SYMBOL_COUNT] = {'])
    for s in profile['symbols']:
        lines.append('    {%s, 0x%xu, 0x%xu},' % (json.dumps(s['name']) if s['name'] else '0', s['section'], s['value']))
    lines.extend(['};', ''])
    for i, row in enumerate(profile['rows']):
        byte_array('owner_audio_metadata_profile_row_%d_bytes' % i, bytes.fromhex(row['bytes']))
        if row['relocs']:
            lines.append('static const struct owner_audio_metadata_profile_reloc owner_audio_metadata_profile_row_%d_relocs[%d] = {' % (i, len(row['relocs'])))
            for r in row['relocs']:
                lines.append('    {%uu, %uu, %uu},' % (r['offset'], r['type'], r['symbol']))
            lines.extend(['};', ''])
    lines.append('static const struct owner_audio_metadata_profile_row owner_audio_metadata_profile_rows[OWNER_AUDIO_METADATA_PROFILE_ROW_COUNT] = {')
    for i, r in enumerate(profile['rows']):
        lines.append('    {%uu, 0x%xu, %uu, %uu, owner_audio_metadata_profile_row_%d_bytes, %s},' %
                     (r['section'], r['offset'], r['size'], len(r['relocs']), i,
                      'owner_audio_metadata_profile_row_%d_relocs' % i if r['relocs'] else '0'))
    lines.extend(['};', ''])
    byte_array('owner_audio_metadata_profile_build_id', bytes.fromhex(profile['build_id']))
    lines.extend(['#endif', ''])
    return '\n'.join(lines).encode('ascii')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('stock_symbols', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    inputs = [args.candidate, args.stock_symbols]
    require(all(args.output.resolve() != p.resolve() for p in inputs), 'Input overwrite forbidden')
    require(not os.path.lexists(args.output), 'Output already exists')
    profile = build_profile(bounded_read(args.candidate, 16*1024*1024),
                            bounded_read(args.stock_symbols, 2*1024*1024))
    output = render(profile)
    with args.output.open('xb') as stream:
        stream.write(output)
    print(json.dumps(dict(output_sha256=digest(output), output_bytes=len(output),
                         sections=len(profile['sections']), symbols=len(profile['symbols']),
                         rows=len(profile['rows']), raw_bytes=sum(r['size'] for r in profile['rows']),
                         relocations=sum(len(r['relocs']) for r in profile['rows']),
                         hardware_access=False), sort_keys=True))


if __name__ == '__main__':
    main()
