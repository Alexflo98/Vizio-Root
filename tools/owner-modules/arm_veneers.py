"""Add ARM-state external-call veneers to copies of unsigned ELF32 modules.

For the MG186 owner kernel only. This is an offline transform, never a loader.
It extends existing executable sections and their existing EHABI tables while
preserving the module structure and every original symbol's section/offset.
Original symbol indices are remapped when new local mapping symbols are added.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct

SHDR = struct.Struct('<10I')
SYM = struct.Struct('<IIIBBH')
REL = struct.Struct('<II')
BRANCHES = {1, 28, 29}  # PC24, CALL, JUMP24
PREFIX = '__owner_veneer_'
SIGNATURE_MAGIC = b'~Module signature appended~\n'


def require(condition, message):
    if not condition:
        raise ValueError(message)


def unsigned_payload(data, explicitly_strip=False):
    """Decode the Linux 3.18 trailer; never claim a modified copy is signed."""
    if not data.endswith(SIGNATURE_MAGIC):
        return data, None
    require(explicitly_strip, 'Signed input requires explicit stripping for the owner kernel')
    require(len(data) >= 52 + 12 + len(SIGNATURE_MAGIC), 'Truncated signature trailer')
    end = len(data) - len(SIGNATURE_MAGIC)
    algo, digest, kind, signer, key, pad, size = struct.unpack('>5B3sI', data[end-12:end])
    require(pad == bytes(3) and kind == 1 and 0 < size <= 65536,
            'Unsupported Linux 3.18 signature trailer')
    length = end - 12 - size - signer - key
    require(length >= 52, 'Signature extends outside input')
    payload = data[:length]
    Elf(payload)  # Every ELF section and header must survive the removal.
    return payload, dict(algorithm=algo, digest=digest, id_type=kind,
                         signer_bytes=signer, key_id_bytes=key, signature_bytes=size,
                         removed_bytes=len(data)-length, cryptographically_verified=False)


class Elf:
    def __init__(self, data):
        self.raw = bytes(data)
        require(len(data) >= 52 and data[:7] == b'\x7fELF\x01\x01\x01',
                'Expected little-endian ELF32')
        require(struct.unpack_from('<HHI', data, 16) == (1, 40, 1),
                'Expected ARM relocatable ELF')
        require(struct.unpack_from('<I', data, 28)[0] == 0 and
                struct.unpack_from('<H', data, 44)[0] == 0, 'Program headers unsupported')
        require(not data.endswith(b'~Module signature appended~\n'),
                'Signed modules must not be transformed')
        require(not struct.unpack_from('<I', data, 36)[0] & 0x00800000, 'BE8 unsupported')
        shoff = struct.unpack_from('<I', data, 32)[0]
        entsize, count, self.names_index = struct.unpack_from('<HHH', data, 46)
        require(entsize == 40 and 1 < count < 0xff00 and self.names_index < count,
                'Unsupported section table')
        require(shoff + 40 * count <= len(data), 'Truncated section table')
        self.headers = [list(SHDR.unpack_from(data, shoff + i * 40)) for i in range(count)]
        for h in self.headers:
            require(h[1] not in (4, 17, 18), 'RELA, GROUP and extended symbol indices unsupported')
            if h[1] != 8:
                require(h[4] + h[5] <= len(data), 'Truncated section')
        self.parts = [bytearray(data[h[4]:h[4]+h[5]]) if h[1] != 8 else bytearray()
                      for h in self.headers]
        self.names = [self.string(self.names_index, h[0]) for h in self.headers]
        require(len(set(self.names)) == len(self.names), 'Duplicate section names')
        self.byname = {n: i for i, n in enumerate(self.names)}
        tables = [i for i, h in enumerate(self.headers) if h[1] == 2]
        require(len(tables) == 1, 'Expected one symbol table')
        self.symidx = tables[0]
        sh = self.headers[self.symidx]
        require(sh[9] == 16 and sh[5] % 16 == 0 and sh[6] < count,
                'Invalid symbol table')
        self.stridx = sh[6]
        self.symbols = list(SYM.iter_unpack(self.parts[self.symidx]))
        require(0 < sh[7] <= len(self.symbols), 'Invalid local symbol boundary')
        for i, s in enumerate(self.symbols):
            require((s[3] >> 4 == 0) == (i < sh[7]), 'Unordered local symbols')
            self.string(self.stridx, s[0])
        for i, h in enumerate(self.headers):
            if h[1] == 9:
                require(h[9] == 8 and h[5] % 8 == 0 and h[6] == self.symidx and h[7] < count,
                        'Invalid relocation section')
                for at, info in REL.iter_unpack(self.parts[i]):
                    require(info >> 8 < len(self.symbols), 'Invalid relocation symbol')
                    require(at + 4 <= self.headers[h[7]][5], 'Relocation outside target section')

    def string(self, section, offset):
        require(section < len(self.parts) and offset < len(self.parts[section]), 'Invalid string offset')
        data = self.parts[section]
        end = data.find(0, offset)
        require(end >= 0, 'Unterminated string')
        return bytes(data[offset:end]).decode('utf-8')

    def symbol_name(self, index):
        return self.string(self.stridx, self.symbols[index][0])

    def serialize(self):
        out = bytearray(self.raw)
        original = Elf(self.raw)
        for i, part in enumerate(self.parts):
            if part == original.parts[i]:
                continue
            h = self.headers[i]
            require(h[1] != 8, 'Cannot serialize NOBITS contents')
            alignment = max(4, h[8])
            require(alignment & (alignment-1) == 0 and alignment <= 65536, 'Invalid alignment')
            out.extend(bytes((-len(out)) % alignment))
            h[4], h[5] = len(out), len(part)
            out.extend(part)
        out.extend(bytes((-len(out)) % 4))
        struct.pack_into('<I', out, 32, len(out))
        for h in self.headers:
            out.extend(SHDR.pack(*h))
        return bytes(out)


def transform(data, strip_signature=False):
    original = data
    data, removed_signature = unsigned_payload(data, strip_signature)
    elf = Elf(data)
    require(not any(elf.symbol_name(i).startswith(PREFIX) for i in range(len(elf.symbols))),
            'Module already contains owner veneers')
    require('.gnu.linkonce.this_module' in elf.byname, 'No Linux module structure')
    local_end = elf.headers[elf.symidx][7]
    veneer_by_key, veneers, calls = {}, [], []
    rel_for_target = {}
    for i, h in enumerate(elf.headers):
        if h[1] == 9:
            require(h[7] not in rel_for_target, 'Multiple relocation tables for one section')
            rel_for_target[h[7]] = i
    for ri, h in enumerate(elf.headers):
        if h[1] != 9 or not elf.headers[h[7]][2] & 2:
            continue
        target = h[7]
        for number, (at, info) in enumerate(REL.iter_unpack(elf.parts[ri])):
            symbol, kind = info >> 8, info & 255
            if elf.symbols[symbol][5] != 0:
                continue
            require(kind not in (10, 30), 'Thumb external branches unsupported')
            if kind not in BRANCHES:
                continue
            name = elf.names[target]
            require(name in ('.text', '.init.text', '.exit.text', '.devinit.text',
                             '.devexit.text', '.text.unlikely', '.text.hot'),
                    'Unsupported executable section ' + name)
            require(elf.headers[target][2] & 6 == 6 and at % 4 == 0, 'Unaligned ARM branch')
            word = struct.unpack_from('<I', elf.parts[target], at)[0]
            require(word & 0x0e000000 == 0x0a000000 and word >> 28 != 15,
                    'Expected ARM B/BL, not BLX or other instruction')
            require(elf.symbols[symbol][3] >> 4 == 1, 'Weak external branches unsupported')
            addend = (word & 0xffffff) << 2
            if addend & 0x02000000:
                addend -= 0x04000000
            destination_addend = addend + 8
            key = target, symbol, destination_addend
            if key not in veneer_by_key:
                vi = len(veneers)
                veneer_by_key[key] = vi
                unwind_name = '.ARM.exidx' + ('' if name == '.text' else name)
                require(unwind_name in elf.byname, 'Missing EHABI table for ' + name)
                ui = elf.byname[unwind_name]
                require(elf.headers[ui][1] == 0x70000001 and elf.headers[ui][6] == target and
                        len(elf.parts[ui]) % 8 == 0 and ui in rel_for_target,
                        'Unsupported EHABI table for ' + name)
                veneers.append(dict(section=target, external=symbol, addend=destination_addend,
                                    unwind=ui, symbol=local_end + 3*vi))
            calls.append(dict(relsec=ri, number=number, section=target, offset=at,
                              kind=kind, veneer=veneer_by_key[key], original_symbol=symbol))
    require(veneers, 'No supported external branches to transform')
    added_locals = 3 * len(veneers)
    require(len(elf.symbols) + added_locals < 0x1000000, 'Too many symbols')
    def remap(index):
        return index if index < local_end else index + added_locals
    # Update every original relocation, including debug records, for the new locals.
    for ri, h in enumerate(elf.headers):
        if h[1] == 9:
            for at in range(0, len(elf.parts[ri]), 8):
                old_info = struct.unpack_from('<I', elf.parts[ri], at+4)[0]
                struct.pack_into('<I', elf.parts[ri], at+4, (remap(old_info >> 8) << 8) | (old_info & 255))
    new_symbols = bytearray()
    def name_offset(name):
        at = len(elf.parts[elf.stridx])
        elf.parts[elf.stridx].extend(name.encode() + b'\0')
        return at
    for vi, v in enumerate(veneers):
        ti, ui = v['section'], v['unwind']
        code = elf.parts[ti]
        require(len(code) % 4 == 0, 'Executable section is not word aligned')
        at = len(code)
        require(at + 8 < 0x01f00000, 'Section too large for local veneers')
        v['offset'] = at
        # LDR pc,[pc,#-4] followed by its relocated destination. No register,
        # flags, SP or LR is clobbered by the veneer itself.
        code.extend(struct.pack('<II', 0xe51ff004, v['addend'] & 0xffffffff))
        elf.parts[rel_for_target[ti]].extend(REL.pack(at+4, (remap(v['external']) << 8) | 2))
        new_symbols.extend(SYM.pack(name_offset(PREFIX + str(vi)), at, 4, 2, 0, ti))
        new_symbols.extend(SYM.pack(name_offset('$a.owner' + str(vi)), at, 0, 0, 0, ti))
        new_symbols.extend(SYM.pack(name_offset('$d.owner' + str(vi)), at+4, 0, 0, 0, ti))
        unwind_at = len(elf.parts[ui])
        # EHABI compact personality 0: finish, with untouched SP and return LR.
        elf.parts[ui].extend(struct.pack('<II', 0, 0x80b0b0b0))
        elf.parts[rel_for_target[ui]].extend(REL.pack(unwind_at, (v['symbol'] << 8) | 42))
    for c in calls:
        symbol = veneers[c['veneer']]['symbol']
        struct.pack_into('<I', elf.parts[c['relsec']], c['number']*8+4, (symbol << 8) | c['kind'])
        old_word = struct.unpack_from('<I', elf.parts[c['section']], c['offset'])[0]
        struct.pack_into('<I', elf.parts[c['section']], c['offset'], (old_word & 0xff000000) | 0xfffffe)
    old_symbols = elf.parts[elf.symidx]
    cut = local_end * 16
    elf.parts[elf.symidx] = old_symbols[:cut] + new_symbols + old_symbols[cut:]
    elf.headers[elf.symidx][7] += added_locals
    result = elf.serialize()
    checked = Elf(result)
    header_section = elf.byname['.gnu.linkonce.this_module']
    require(checked.parts[header_section] == Elf(data).parts[header_section], 'Module structure changed')
    report = dict(input_sha256=hashlib.sha256(original).hexdigest(),
                  unsigned_input_sha256=hashlib.sha256(data).hexdigest(),
                  output_sha256=hashlib.sha256(result).hexdigest(),
                  calls=len(calls), veneers=len(veneers), added_text_bytes=8*len(veneers),
                  added_unwind_bytes=8*len(veneers), added_local_symbols=added_locals,
                  sections={elf.names[i]: sum(v['section']==i for v in veneers)
                            for i in sorted({v['section'] for v in veneers})},
                  module_structure_unchanged=True, removed_signature=removed_signature,
                  output_is_unsigned=True)
    return result, report


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('input', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--expect-sha256', required=True)
    p.add_argument('--strip-module-signature', action='store_true',
                   help='Explicitly remove a Linux 3.18 trailer from the COPY for the owner kernel')
    args = p.parse_args()
    require(args.input.resolve() != args.output.resolve(), 'In-place changes forbidden')
    require(not args.output.exists(), 'Output already exists')
    data = args.input.read_bytes()
    require(hashlib.sha256(data).hexdigest() == args.expect_sha256.lower(), 'Input hash mismatch')
    result, report = transform(data, args.strip_module_signature)
    with args.output.open('xb') as f:
        f.write(result)
    args.output.with_suffix(args.output.suffix + '.json').write_text(json.dumps(report, indent=2)+'\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
