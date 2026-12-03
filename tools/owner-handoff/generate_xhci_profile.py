#!/usr/bin/env python3
"""Generate private retained xHCI compatibility data from exact stock inputs.

This is an offline raw-Image reader, not a firmware writer or live checker.
Expected initialized hc_driver fields are decoded from the pinned initializer
and its init-only overrides; those discarded ranges are never emitted as live
read targets. Generated vendor bytes belong in a private include. Matching the
selected profile is not authentication of the whole kernel or driver.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct

IMAGE_SHA256 = '5ff340ee26c17dec7c5e44fa598b277dae9502b4369575c808a66691b80e7883'
MAP_SHA256 = '39d4a7711bf635e874ece81a08947e986f126afea898f3b10436dfd7dc2fd3ec'
IMAGE_BASE = 0xc0008000
SYMBOLS = (
    ('mtk_xhci_driver', 0xc05ded28), ('xhci_mtk_hc_driver', 0xc05cb128),
    ('xhci_mtk_probe', 0xc0258524), ('xhci_gen_setup', 0xc02478b8),
    ('xhci_init_driver', 0xc0246734), ('xhci_mtk_remove', 0xc02584ac),
    ('xhci_mtk_setup', 0xc0258a94), ('xhci_run', 0xc0247ccc),
    ('xhci_stop', 0xc0247674), ('xhci_shutdown', 0xc02475e4),
    ('xhci_irq', 0xc0252de8), ('mtk_xhci_of_match', 0xc0430150),
    ('xhci_mtk_pm_ops', 0xc04302d8),
)
ROWS = (
    ('xhci_mtk_probe', 0xc0258524, 1392,
     '40b1800357d62a6210b3590668bbbf5038998bb21c2253717ab70e727d7d0f79'),
    ('xhci_gen_setup', 0xc02478b8, 792,
     '3a25e7633204f80d39bea2f293b549a11597b77f1463ec01de7a1d1dd004adfa'),
    ('xhci_init_driver', 0xc0246734, 460,
     'dc2345feca1efe8c6fe7e0c2e5a0277bd8eee2afefaffa6106cd5a998c9e4a01'),
    ('driver_name', 0xc0516cb5, 9,
     '4cb756309a4ba7ad14ff4260976151cf4db82e08e00bf4277aa825be6f11a673'),
    ('mtk_xhci_of_match', 0xc0430150, 392,
     '81f7847c9d7f833c610208331b9c2c9c09f6b594d235c93ebaec07ce4fdb0e94'),
)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(raw):
    return hashlib.sha256(raw).hexdigest()


def bounded_read(path, maximum):
    with Path(path).open('rb') as stream:
        raw = stream.read(maximum + 1)
    require(len(raw) <= maximum, 'Input exceeds bound: ' + str(path))
    return raw


def build_profile(image, symbol_map):
    """Return selected serializable data after immutable whole-input gates."""
    require(digest(image) == IMAGE_SHA256, 'Stock Image SHA256 mismatch')
    require(digest(symbol_map) == MAP_SHA256, 'Stock symbol-map SHA256 mismatch')
    names = {}
    for line in symbol_map.decode('ascii').splitlines():
        fields = line.split()
        require(len(fields) == 3 and re.fullmatch('[0-9a-f]{8}', fields[0]) and
                len(fields[1]) == 1, 'Malformed stock symbol record')
        names.setdefault(fields[2], []).append(int(fields[0], 16))

    def symbol(name, address):
        require(names.get(name) == [address], 'Missing/ambiguous/changed symbol: ' + name)
        return address

    def raw(address, size):
        offset = address - IMAGE_BASE
        require(size > 0 and offset >= 0 and offset + size <= len(image),
                'Selected range outside Image')
        return image[offset:offset + size]

    def word(address):
        require(address % 4 == 0, 'Unaligned initializer word')
        return struct.unpack('<I', raw(address, 4))[0]

    def words(address, expected):
        require([word(address + 4 * i) for i in range(len(expected))] == list(expected),
                'Initializer instruction contract changed')

    init_begin = symbol('__init_begin', 0xc0589000)
    init_end = symbol('__init_end', 0xc05b3c00)
    symbols = []
    for name, address in SYMBOLS:
        symbol(name, address)
        require(not init_begin <= address < init_end, 'Live symbol in discarded init')
        symbols.append(dict(name=name, address=address))
    rows = []
    for label, address, size, pin in ROWS:
        data = raw(address, size)
        require(address + size <= init_begin or address >= init_end,
                'Live read overlaps discarded init')
        require(digest(data) == pin, 'Selected retained row changed: ' + label)
        rows.append(dict(label=label, address=address, size=size, sha256=pin, bytes=data.hex()))
    require(raw(0xc0516cb5, 9) == b'xhci-mtk\0', 'Driver name changed')

    # These are OFFLINE derivation inputs only. Never put them in live rows.
    initializer = symbol('xhci_mtk_init', 0xc059e6f8)
    overrides = symbol('xhci_mtk_overrides', 0xc05afa30)
    require(init_begin <= initializer < init_end and init_begin <= overrides < init_end,
            'Expected init-only derivation inputs')
    init_data = raw(initializer, 44)
    require(digest(init_data) ==
            'e964c08e811ec52f7314a9fcd3d5986e00968b7d775c4e1b1da0f9cce517a1fc',
            'Platform initializer changed')
    words(0xc059e718, (0xc05cb128, overrides, 0xc05ded28))
    override_values = [word(overrides + i * 4) for i in range(3)]
    require(override_values == [0xac0, 0xc0258a94, 0], 'Init-only overrides changed')
    require(raw(0xc05cb128, 172) == bytes(172), 'Expected uninitialized hc_driver storage')

    # Positive ARM LDR r3,[pc,#imm] followed by STR r3,[r4,#field].
    # This is a bounded recipe for the pinned compiled initializer, not a general
    # ARM emulator or source-family sizeof inference.
    hc_fields = {}
    for pc, offset in ((0xc0246754, 0), (0xc024675c, 4), (0xc024676c, 12),
                       (0xc024677c, 24), (0xc0246784, 36), (0xc024678c, 40)):
        insn = word(pc)
        require(insn & 0xfffff000 == 0xe59f3000 and
                word(pc + 4) == 0xe5843000 | offset, 'Initializer literal/store changed')
        target = pc + 8 + (insn & 0xfff)
        require(0xc0246734 <= target <= 0xc0246734 + 460 - 4,
                'Initializer literal outside retained function')
        hc_fields[offset] = word(target)
    words(0xc0246764, (0xe3a03004, 0xe5843008))
    words(0xc0246774, (0xe3a03045, 0xe5843010))
    words(0xc024685c, (0xe5953000, 0xe2833004, 0xe5843008,
                       0xe5953004, 0xe3530000, 0x15843014,
                       0xe5953008, 0xe3530000, 0x15843018))
    hc_fields[8] = override_values[0] + 4
    hc_fields[16] = 0x45
    hc_fields[20] = override_values[1]
    require(hc_fields == {0: 0xc05121d1, 4: 0xc05121da, 8: 0xac4, 12: 0xc0252de8,
                          16: 0x45, 20: 0xc0258a94, 24: 0xc0247ccc,
                          36: 0xc0247674, 40: 0xc02475e4}, 'Initialized fields changed')
    platform = {0: 0xc0258524, 4: 0xc02584ac, 0x14: 0xc0516cb5,
                0x1c: 0, 0x28: 0xc0430150, 0x48: 0xc04302d8}
    fields = []
    for offset, expected in sorted(platform.items()):
        address = 0xc05ded28 + offset
        require(word(address) == expected, 'Selected immutable platform field changed')
        fields.append(dict(address=address, value=expected))
    fields += [dict(address=0xc05cb128 + offset, value=value)
               for offset, value in sorted(hc_fields.items())]
    require(len(symbols) == 13 and len(rows) == 5 and sum(r['size'] for r in rows) == 3045
            and len(fields) == 15, 'Descriptor counts changed')
    return dict(profile='mg186-xhci-retained-v1', image_sha256=IMAGE_SHA256,
                map_sha256=MAP_SHA256, symbols=symbols, rows=rows, fields=fields,
                private_bytes=hc_fields[8], offline_init=dict(address=initializer,
                size=44, sha256=digest(init_data), overrides_address=overrides,
                overrides_words=override_values, overrides_sha256=digest(raw(overrides, 12))))


def render(profile):
    lines = ['/* Private generated MG186 xHCI retained data; do not publish vendor bytes. */',
             '/* Image SHA256 ' + profile['image_sha256'] + ' */',
             '/* Symbol-map SHA256 ' + profile['map_sha256'] + ' */',
             'static const struct owner_xhci_profile_symbol owner_xhci_profile_symbols[] = {']
    for row in profile['symbols']:
        lines.append('    {"%s", 0x%08xu},' % (row['name'], row['address']))
    lines.append('};')
    for i, row in enumerate(profile['rows']):
        lines.append('static const uint8_t owner_xhci_profile_bytes_%d[] = {' % i)
        data = bytes.fromhex(row['bytes'])
        for at in range(0, len(data), 16):
            lines.append('    ' + ','.join('0x%02x' % b for b in data[at:at + 16]) + ',')
        lines.append('};')
    lines.append('static const struct owner_xhci_profile_row owner_xhci_profile_rows[] = {')
    for i, row in enumerate(profile['rows']):
        lines.append('    {0x%08xu, %du, owner_xhci_profile_bytes_%d},' %
                     (row['address'], row['size'], i))
    lines += ['};', 'static const struct owner_xhci_profile_field owner_xhci_profile_fields[] = {']
    for row in profile['fields']:
        lines.append('    {0x%08xu, 0x%08xu},' % (row['address'], row['value']))
    lines += ['};', 'static const uint32_t owner_xhci_profile_private_bytes = 0x%08xu;' %
              profile['private_bytes'], '']
    return '\n'.join(lines).encode('ascii')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('symbol_map', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args(argv)
    try:
        require(args.output.resolve() not in (args.image.resolve(), args.symbol_map.resolve()),
                'Output must differ from both inputs')
        profile = build_profile(bounded_read(args.image, 8 * 1024 * 1024),
                                bounded_read(args.symbol_map, 2 * 1024 * 1024))
        generated = render(profile)
        with args.output.open('xb') as stream:
            stream.write(generated)
        print(json.dumps(dict(output_sha256=digest(generated), output_bytes=len(generated),
                              symbols=13, rows=5, fields=15, raw_bytes=3045), sort_keys=True))
    except (OSError, ValueError, UnicodeError) as error:
        parser.exit(1, str(error) + '\n')


if __name__ == '__main__':
    main()
