#!/usr/bin/env python3
"""Generate private compatibility bytes for the exact archived MG186 Star driver.

Offline only. Generated vendor bytes stay private; this is neither a firmware
writer nor whole-kernel authentication. Mutable driver registration and global
device-pointer contents are not copied into the live comparison rows.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct

IMAGE_SHA256 = '5ff340ee26c17dec7c5e44fa598b277dae9502b4369575c808a66691b80e7883'
MAP_SHA256 = '39d4a7711bf635e874ece81a08947e986f126afea898f3b10436dfd7dc2fd3ec'
BASE = 0xc0008000
SYMBOLS = (
    ('star_pdrv', 0xc05de43c), ('star_netdev_ops', 0xc042e8c8),
    ('star_probe', 0xc0228b38), ('star_remove', 0xc0228a94),
    ('star_resume', 0xc02293b0), ('star_resume_thread', 0xc02286ec),
    ('star_suspend', 0xc022a450), ('__rtnl_unlock', 0xc0312b48),
    ('rtnl_mutex', 0xc05e5f98), ('pm_mutex', 0xc05d29a8),
    ('star_pdev', 0xc0712a5c),
)
ROWS = (
    (0xc0228b38, 1128, '58f7a4cf5768afe60711ccc589a205a9318fe08fee5fd8b7a26bdbb07e58daae'),
    (0xc0228a94, 164, 'b94d39022af77b6ef187483fb24e8ea6a9b2c447aacc9e544319d6b352116b63'),
    (0xc02293b0, 168, '35edcae7cacc3caba67cb02df6cc8f43943409a1b48ccb15cbf5895df366f307'),
    (0xc02286ec, 936, 'b858491151b4982fff6ff0ab974111653a2546cd5bb4f94999eed336b3d9144d'),
    (0xc022a450, 772, 'f4e6536efbc283982fe81401a1a8bdb656271040faa46f1a85871874680adc4d'),
    (0xc042e8c8, 208, '8d9635fa90e5586edcdbd7b486b44e834f52eb4d9bd9e667e4f76fa43f6655e6'),
    (0xc0312b48, 12, '1dc56217d2f6089ea623c528a3c8eebe772066031e82b58f8bfcf448a3609057'),
    (0xc050d02f, 9, 'c3cedb92b04dd567efd96dc2915daf377b457495e81fc25b33d9ac4ff95e6cae'),
)
# Stable selected platform_driver fields; driver.bus/private registration omitted.
PLATFORM_FIELDS = ((0, 0xc0228b38), (4, 0xc0228a94), (8, 0),
                   (12, 0xc022a450), (16, 0xc02293b0), (20, 0xc050d02f),
                   (28, 0), (40, 0), (72, 0))


def need(ok, message):
    if not ok:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def bounded(path, size):
    with Path(path).open('rb') as stream:
        data = stream.read(size + 1)
    need(len(data) <= size, 'Input exceeds limit')
    return data


def build_profile(image, symbol_map):
    need(sha(image) == IMAGE_SHA256, 'Stock Image digest mismatch')
    need(sha(symbol_map) == MAP_SHA256, 'Stock symbol-map digest mismatch')
    symbols = {}
    for line in symbol_map.decode('ascii').splitlines():
        fields = line.split()
        need(len(fields) == 3 and re.fullmatch('[0-9a-f]{8}', fields[0]) and
             len(fields[1]) == 1, 'Malformed symbol record')
        symbols.setdefault(fields[2], []).append(int(fields[0], 16))
    need(symbols.get('__init_begin') == [0xc0589000] and
         symbols.get('__init_end') == [0xc05b3c00], 'Init boundaries changed')
    for name, address in SYMBOLS:
        need(symbols.get(name) == [address], 'Changed/ambiguous symbol: ' + name)
        need(not 0xc0589000 <= address < 0xc05b3c00, 'Discarded symbol')

    def raw(address, size):
        at = address - BASE
        need(size > 0 and at >= 0 and at + size <= len(image), 'Range outside Image')
        need(address + size <= 0xc0589000 or address >= 0xc05b3c00,
             'Live range overlaps discarded init')
        return image[at:at + size]

    rows = []
    for address, size, digest in ROWS:
        data = raw(address, size)
        need(sha(data) == digest, 'Retained row changed')
        rows.append(dict(address=address, size=size, sha256=digest, bytes=data.hex()))
    need(raw(0xc050d02f, 9) == b'star-eth\0', 'Driver name changed')
    fields = []
    for offset, expected in PLATFORM_FIELDS:
        address = 0xc05de43c + offset
        need(struct.unpack('<I', raw(address, 4))[0] == expected, 'Platform field changed')
        fields.append(dict(address=address, value=expected))
    need(sum(row['size'] for row in rows) == 3397, 'Row byte total changed')
    return dict(profile='mg186-star-retained-v1', image_sha256=IMAGE_SHA256,
                map_sha256=MAP_SHA256, symbols=[dict(name=n, address=a) for n, a in SYMBOLS],
                rows=rows, fields=fields)


def render(profile):
    lines = ['/* Private generated Star retained profile; do not publish vendor bytes. */',
             '/* Image SHA256 ' + profile['image_sha256'] + ' */',
             'static const struct owner_star_profile_symbol owner_star_profile_symbols[] = {']
    lines += ['    {"%s", 0x%08xu},' % (r['name'], r['address']) for r in profile['symbols']]
    lines.append('};')
    for i, row in enumerate(profile['rows']):
        lines.append('static const uint8_t owner_star_profile_bytes_%d[] = {' % i)
        data = bytes.fromhex(row['bytes'])
        for at in range(0, len(data), 16):
            lines.append('    ' + ','.join('0x%02x' % b for b in data[at:at + 16]) + ',')
        lines.append('};')
    lines.append('static const struct owner_star_profile_row owner_star_profile_rows[] = {')
    lines += ['    {0x%08xu, %du, owner_star_profile_bytes_%d},' %
              (r['address'], r['size'], i) for i, r in enumerate(profile['rows'])]
    lines += ['};', 'static const struct owner_star_profile_field owner_star_profile_fields[] = {']
    lines += ['    {0x%08xu, 0x%08xu},' % (r['address'], r['value']) for r in profile['fields']]
    return ('\n'.join(lines + ['};', ''])).encode('ascii')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('symbol_map', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args(argv)
    try:
        need(args.output.resolve() not in (args.image.resolve(), args.symbol_map.resolve()),
             'Output aliases an input')
        data = render(build_profile(bounded(args.image, 8 * 1024 * 1024),
                                    bounded(args.symbol_map, 2 * 1024 * 1024)))
        with args.output.open('xb') as stream:
            stream.write(data)
        print(json.dumps(dict(sha256=sha(data), bytes=len(data), symbols=11,
                              rows=8, fields=9, raw_bytes=3397)))
    except (OSError, ValueError, UnicodeError) as error:
        parser.exit(1, str(error) + '\n')


if __name__ == '__main__':
    main()
