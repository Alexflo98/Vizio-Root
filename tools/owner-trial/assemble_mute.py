#!/usr/bin/env python3
"""Assemble an offline MG186 mute package from independently pinned inputs.

No SSH, device access, builds or launch. Captured consistency is not live
ownership. The CLI requires explicit external JSON pins and run identity.
"""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import stat
import struct
import time
import zlib

ROOT = Path(__file__).resolve().parents[2]

def load_helper(name, relative):
    spec = importlib.util.spec_from_file_location(name, ROOT / relative)
    module = importlib.util.module_from_spec(spec)
    # dataclasses in the DT helper resolve their module during decoration.
    import sys
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module

DT = load_helper('mute_assembler_dt', 'tools/owner-audio/reserve_dtb.py')
PACK = load_helper('mute_assembler_pack', 'tools/owner-modules/pack_mute_diag.py')
RAM = load_helper('mute_assembler_ram', 'tools/owner-modules/ram_log_receipt.py')
EXPECTED_MODULE_SHA256 = '67c73c6ded296a0da6fe51c42fd69f223485091e0481673a42fd4cd51ff2f0f1'
BUILD_KEYS = {'image', 'kernel_symbols', 'config', 'initramfs', 'init', 'module', 'zimage',
              'compressed_symbols', 'base_dtb', 'replay'}
CAPTURE_KEYS = {'ram_cached', 'ram_uncached', 'memory_reg', 'usb_marker',
                'osd_metadata_before', 'osd_metadata_after',
                'osd_table_before', 'osd_table_after'}
MAX_FILE = 32 * 1024 * 1024
STAGE_BYTES = 4 * 1024 * 1024
PLANES = (0xf0021100, 0xf0021200, 0xf0021300, 0xf0021900, 0xf0021700)
BLACKLIST = 'trusty_driver_init,trusty_fiq_driver_init,tipc_init,trusty_irq_driver_init,trusty_virtio_driver_init'
USB_ARGS = {'usbpwrgpio': '-1:-1,213:1,-1:-1,-1:-1',
            'usbocgpio': '-1:-1,404:0,-1:-1,-1:-1', 'usbportusing': '0,1,1,0'}

def need(ok, message):
    if not ok:
        raise ValueError(message)

def sha(data):
    return hashlib.sha256(data).hexdigest()

def keys(obj, expected, label):
    need(type(obj) is dict and set(obj) == set(expected), 'Unexpected fields: ' + label)

def uint(value, label, maximum=0xffffffff):
    need(type(value) is int and 0 <= value <= maximum, 'Invalid integer: ' + label)
    return value

def digest(value):
    need(type(value) is str and re.fullmatch('[0-9a-f]{64}', value), 'Invalid SHA256')
    return value

def strict_json(data):
    def pairs(rows):
        out = {}
        for name, value in rows:
            need(name not in out, 'Duplicate JSON key: ' + name)
            out[name] = value
        return out
    need(len(data) <= 1024 * 1024, 'JSON too large')
    try:
        return json.loads(data, object_pairs_hook=pairs,
                          parse_constant=lambda _: (_ for _ in ()).throw(ValueError('Nonfinite JSON')))
    except (UnicodeError, json.JSONDecodeError, RecursionError) as exc:
        raise ValueError('Invalid JSON') from exc

def span(start, length, label):
    uint(start, label); uint(length, label)
    need(length > 0 and start + length <= 0x100000000, 'Invalid span: ' + label)
    return start, start + length

def overlap(a, b):
    return a[0] < b[1] and b[0] < a[1]

def contains(ranges, value):
    return any(a <= value[0] and value[1] <= b for a, b in ranges)

def align(value, unit=4096):
    return (value + unit - 1) & -unit

def artifact_bytes(records, names, blobs):
    keys(records, names, 'artifact inventory')
    for name in names:
        record = records[name]
        keys(record, {'path', 'bytes', 'sha256'}, name)
        need(type(record['path']) is str and 0 < len(record['path']) <= 256, 'Invalid artifact path')
        parts = Path(record['path']).parts
        need(not Path(record['path']).is_absolute() and parts and
             all(p not in ('.', '..') for p in parts), 'Unsafe artifact path')
        uint(record['bytes'], name, MAX_FILE)
        need(record['bytes'] > 0 and type(blobs.get(name)) is bytes and
             len(blobs[name]) == record['bytes'] and sha(blobs[name]) == digest(record['sha256']),
             'Artifact bytes/hash mismatch: ' + name)

def symbols(data):
    need(len(data) <= 4 * 1024 * 1024, 'Symbol file too large')
    result = {}
    try:
        for row in data.decode('ascii').splitlines():
            fields = row.split()
            if len(fields) != 3:
                continue
            address, kind, name = fields
            need(re.fullmatch('[0-9a-fA-F]{1,8}', address) and len(kind) == 1,
                 'Malformed symbol row')
            used = {'_text', '_end', '_edata', 'LC0', 'swapper_pg_dir', '__initramfs_start',
                    '__initramfs_size', 'input_data', 'input_data_end', 'zreladdr',
                    'do_decompress', 'lzo1x_decompress_safe', 'owner_decomp_hash'}
            if name in result:
                need(name not in used, 'Duplicate required linked symbol: ' + name)
                continue  # Ordinary kernel nm includes repeated local names.
            result[name] = int(address, 16)
    except UnicodeError as exc:
        raise ValueError('Non-ASCII symbols') from exc
    return result

def word(data, offset):
    uint(offset, 'word offset')
    need(offset + 4 <= len(data), 'Word outside artifact')
    return struct.unpack_from('<I', data, offset)[0]

def fnv32(data):
    value = 2166136261
    for byte in data:
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value

def exact_gzip(data, expected):
    decoder = zlib.decompressobj(16 + zlib.MAX_WBITS)
    try:
        result = decoder.decompress(data, len(expected) + 1)
    except zlib.error as exc:
        raise ValueError('Invalid embedded gzip') from exc
    need(result == expected and decoder.eof and not decoder.unused_data and
         not decoder.unconsumed_tail, 'Embedded archive is not one exact gzip member')

def expected_cpio(init, module):
    need(0 < len(init) <= PACK.INIT_LIMIT and 0 < len(module) <= PACK.MODULE_LIMIT,
         'Mute archive ELF size exceeds fixed limit')
    PACK.validate_elf(init, 2); PACK.validate_elf(module, 1)
    data = PACK.entry('dev', mode=0o40755, inode=1)
    data += PACK.entry('sys', mode=0o40755, inode=2)
    data += PACK.entry('dev/console', mode=0o20600, major=5, minor=1, inode=3)
    data += PACK.entry('init', init, inode=4)
    data += PACK.entry('owner_mute_diag.ko', module, mode=0o100644, inode=5)
    data += PACK.entry('TRAILER!!!', mode=0, inode=6)
    return data + bytes(-len(data) % 512)

def inspect_kernel(build, blobs):
    image, init, module = (blobs[n] for n in ('image', 'init', 'module'))
    need(sha(module) == EXPECTED_MODULE_SHA256, 'Unreviewed mute diagnostic module')
    archive = expected_cpio(init, module)
    need(archive == blobs['initramfs'], 'Noncanonical mute initramfs')
    syms = symbols(blobs['kernel_symbols'])
    for name in ('_text', '_end', 'swapper_pg_dir', '__initramfs_start', '__initramfs_size'):
        need(name in syms, 'Missing kernel symbol: ' + name)
    need(syms['_text'] == 0xc1008000 and syms['swapper_pg_dir'] == 0xc1004000 and
         syms['_text'] + len(image) <= syms['_end'] < 0xc1800000,
         'Unsupported protected kernel layout')
    need(not {'restore_blTimer', 'bl_timer'} & syms.keys(), 'Delayed GPIO writer linked')
    offset = syms['__initramfs_start'] - syms['_text']
    size = word(image, syms['__initramfs_size'] - syms['_text'])
    need(0 <= offset and 0 < size <= len(image) - offset, 'Archive outside Image')
    exact_gzip(image[offset:offset + size], archive)
    for value in (build['run'], build['usb_trial']):
        need(value.encode() + b'\0' in init, 'PID1 run/USB binding missing')
    need(b'arm=1\0' in init and b'/owner_mute_diag.ko\0' in init and
         b'/owner_clock_diag.ko' not in init, 'Wrong PID1 diagnostic binding')
    return (0x01004000, syms['_end'] - 0xc0000000), syms

def inspect_decompressor(build, blobs, log):
    zimage, image = blobs['zimage'], blobs['image']
    d = build['decompressor']
    keys(d, {'profile', 'log_physical', 'heap_bytes', 'stack_bytes', 'code_spans',
             'binding_sites'}, 'decompressor binding')
    need(d['profile'] == 'mg186-mute-atag-off-v1' and d['log_physical'] == log and
         d['heap_bytes'] == 65536 and d['stack_bytes'] == 4096,
         'Unsupported decompressor profile or runtime storage')
    config = blobs['config'].decode('ascii').splitlines()
    for disabled in ('MMC', 'BT'):
        need(config.count('# CONFIG_'+disabled+' is not set') == 1 and
             not any(x.startswith('CONFIG_'+disabled+'=') for x in config),
             'Unaudited GPIO user enabled or not explicitly disabled: '+disabled)
    need(config.count('# CONFIG_ARM_ATAG_DTB_COMPAT is not set') == 1 and
         not any(x.startswith('CONFIG_ARM_ATAG_DTB_COMPAT=') for x in config),
         'ATAG compatibility must be disabled in this new profile')
    need(config.count('CONFIG_KERNEL_LZO=y') == 1 and
         config.count('CONFIG_ARM_APPENDED_DTB=y') == 1, 'Wrong compressed-image format')
    syms = symbols(blobs['compressed_symbols'])
    required = ('_text', '_edata', '_end', 'LC0', 'input_data', 'input_data_end', 'zreladdr',
                'do_decompress', 'lzo1x_decompress_safe')
    need(all(n in syms for n in required), 'Missing compressed linked layout')
    need('atags_to_fdt' not in syms, 'ATAG conversion code remains linked')
    need(syms['_text'] == 0 and syms['zreladdr'] == 0x01008000 and
         48 <= syms['input_data'] < syms['input_data_end'] <= len(zimage) and
         syms['_edata'] == len(zimage) <= syms['_end'] < STAGE_BYTES,
         'Invalid compressed-image layout')
    for name in ('do_decompress', 'lzo1x_decompress_safe'):
        need(0 <= syms[name] < syms['input_data'] and syms[name] % 4 == 0,
             'Decoder entry outside ARM code')
    kernel_syms = symbols(blobs['kernel_symbols'])
    need(syms.get('_kernel_bss_size') == kernel_syms['_end']-kernel_syms['_text']-len(image),
         'Linked decompressor kernel BSS size differs')
    need(word(zimage, 0x24) == 0x016f2818 and word(zimage, 0x28) == 0 and
         word(zimage, 0x2c) == len(zimage), 'Invalid or already appended zImage')
    need(word(zimage, syms['LC0']+28) == align(syms['_end'], 8)+4096,
         'Linked private stack bound differs')
    first, last = syms['input_data'], syms['input_data_end']
    expected_spans = [(0, first), (last, len(zimage)-last)]
    need(type(d['code_spans']) is list and len(d['code_spans']) == 2,
         'Require complete nonpayload code/data binding')
    for supplied, (start, length) in zip(d['code_spans'], expected_spans):
        keys(supplied, {'start', 'length', 'sha256'}, 'code span')
        uint(supplied['start'], 'code start'); uint(supplied['length'], 'code length')
        need((supplied['start'], supplied['length']) == (start, length) and
             sha(zimage[start:start+length]) == digest(supplied['sha256']),
             'Decompressor nonpayload bytes differ')
    values = {'log': log, 'log_end': log + 65536, 'entry': 0x01008000,
              'image_size': len(image), 'image_fnv32': fnv32(image),
              'log_quarter_plus512': (log >> 2) + 512}
    need(type(d['binding_sites']) is list and 6 <= len(d['binding_sites']) <= 128,
         'Missing/bounded decompressor sites')
    seen, covered = set(), set()
    for site in d['binding_sites']:
        keys(site, {'role', 'encoding', 'offset', 'addend'}, 'binding site')
        role, encoding, offset = site['role'], site['encoding'], site['offset']
        need(role in values and encoding in ('u32le', 'arm_mov32', 'arm_add_r7_r9_pair'),
             'Unknown typed binding')
        uint(offset, 'binding offset'); uint(site['addend'], 'binding addend', 65536)
        need(role == 'log' or site['addend'] == 0, 'Only logger field offsets permit an addend')
        value = values[role] + site['addend']
        need(value <= 0xffffffff and offset % 4 == 0, 'Invalid binding value/alignment')
        width = {'u32le': 4, 'arm_mov32': 8, 'arm_add_r7_r9_pair': 12}[encoding]
        need(contains([(0, first), (last, len(zimage))], (offset, offset + width)),
             'Binding site is not within linked code/data')
        need(not any(at in covered for at in range(offset, offset+width)), 'Overlapping binding sites')
        covered.update(range(offset, offset+width))
        if site['addend'] == 0:
            seen.add(role)
        actual = word(zimage, offset)
        if encoding == 'arm_mov32':
            high = word(zimage, offset+4)
            need(actual & 0xfff00000 == 0xe3000000 and high & 0xfff00000 == 0xe3400000 and
                 (actual >> 12) & 15 == (high >> 12) & 15, 'Expected ARM MOVW/MOVT pair')
            imm = lambda w: ((w >> 4) & 0xf000) | (w & 0xfff)
            actual = imm(actual) | (imm(high) << 16)
        elif encoding == 'arm_add_r7_r9_pair':
            # Narrow approved GCC4.8 recipe: ADD r9,r7,#quarter; BL hash;
            # ADD r9,r9,#512. Decode the immediate terms and exact call.
            # The independently reviewed whole-code binding establishes r7's
            # value/control flow; these three instructions alone do not.
            call, second = word(zimage, offset+4), word(zimage, offset+8)
            need(role == 'log_quarter_plus512' and site['addend'] == 0 and
                 actual & 0xfffff000 == 0xe2879000 and
                 second & 0xfffff000 == 0xe2899000 and call & 0xff000000 == 0xeb000000,
                 'Wrong quarter-address instruction recipe')
            displacement = call & 0xffffff
            if displacement & 0x800000:
                displacement -= 1 << 24
            need(offset+12+(displacement << 2) == syms.get('owner_decomp_hash'),
                 'Quarter-address recipe calls another function')
            def immediate(instruction):
                byte, shift = instruction & 255, ((instruction >> 8) & 15)*2
                return ((byte >> shift) | (byte << (32-shift))) & 0xffffffff
            need(immediate(actual) == log >> 2 and immediate(second) == 512,
                 'Wrong quarter-address immediate terms')
            actual = immediate(actual) + immediate(second)
        need(actual == value, 'Wrong decompressor binding: ' + role)
    need(seen == set(values), 'Incomplete typed log/output/size/hash binding')
    payload = zimage[first:last]
    framing = parse_lzop(payload, image)
    replay = strict_json(blobs['replay'])
    keys(replay, {'schema', 'zimage_sha256', 'payload_sha256', 'image_sha256',
                  'image_bytes', 'decoder', 'verifier_sha256'}, 'independent replay')
    need(replay['schema'] == 'mg186-decompress-replay-v1' and
         replay['decoder'] == 'actual-arm-do_decompress' and
         replay['zimage_sha256'] == sha(zimage) and replay['payload_sha256'] == sha(payload) and
         replay['image_sha256'] == sha(image) and replay['image_bytes'] == len(image),
         'Independent replay binds different bytes')
    digest(replay['verifier_sha256'])
    return syms, framing

def memory_ranges(raw):
    need(0 < len(raw) <= 128 and len(raw) % 8 == 0, 'Invalid captured memory reg')
    ranges = [span(a, n, 'System RAM') for a, n in struct.iter_unpack('>II', raw)]
    need(ranges == sorted(ranges) and all(a[1] <= b[0] for a, b in zip(ranges, ranges[1:])),
         'Overlapping/unsorted captured memory')
    return ranges

def captured_osd(capture, blobs, memory):
    meta, table = blobs['osd_metadata_before'], blobs['osd_table_before']
    need(len(meta) == 0x280 and meta == blobs['osd_metadata_after'] and
         len(table) == 120*48 and table == blobs['osd_table_after'], 'Changed/incomplete OSD snapshot')
    need(word(meta, 0) == 0xf0068300 and
         [word(meta, 8+4*i) for i in range(5)] == list(PLANES), 'Wrong OSD metadata layout')
    va = word(meta, 0x268)
    need(0xd0000000 <= va <= 0xdeffe000 and va % 16 == 0, 'Unsupported OSD table direct-map address')
    physical, page = va - 0xc0000000, (va - 0xc0000000) & ~4095
    table_span = (page, page+8192)
    need(physical+len(table) <= table_span[1] and contains(memory, table_span), 'OSD table is not wholly System RAM')
    before, after = capture['registers_before'], capture['registers_after']
    expected = {0x7c00, 0xf0068308, 0xf006830c}
    expected.update(a+off for a in PLANES for off in (0, 0x14, 0x24))
    sections = range(va >> 20, (va+len(table)-1 >> 20)+1)
    expected.update(0x4000+4*s for s in sections)
    keys(before, {hex(a) for a in expected}, 'OSD register capture')
    keys(after, before, 'OSD register recapture')
    for key, value in before.items():
        uint(value, 'register'); uint(after[key], 'register')
        mask = 0xfeffffff if int(key, 16) in PLANES else 0xffffffff
        need((value & mask) == (after[key] & mask), 'OSD registers changed')
    need(before['0x7c00'] & 0xfff00003 == 0xf0000002, 'Wrong captured MMIO section')
    for s in sections:
        need(before[hex(0x4000+4*s)] & 0xfff00003 == ((s << 20)-0xc0000000) | 2,
             'OSD table PGD does not confirm physical address')
    need(before['0xf0068308'] & 0x00010001 == 0 and before['0xf006830c'] & 1 == 0,
         'OSD address translation is enabled')
    spans = [{'name': 'osd-table', 'kind': 'osd_table', 'start': page, 'length': 8192}]
    active = []
    expected_words = (0xe0000000, 0x40000000, 0xe4ff01e0, 0, 0, 0x10001000,
                      0, 0, 0, 0x04380780, 0x438, 0x780)
    for i, base in enumerate(PLANES):
        control = before[hex(base)] & 0xfeffffff
        need(control in (0x0020c000, 0x0020c001), 'Unknown OSD plane configuration')
        enabled = bool(control & 1)
        index = word(meta, 0x1ac+32*i+24)
        header = (before[hex(base+0x14)] << 4) & 0xffffffff
        bitmap = (before[hex(base+0x24)] << 4) & 0xffffffff
        if index >= 120:
            need(not enabled and bitmap == 0, 'Enabled/unknown OSD descriptor')
            continue
        desc = struct.unpack_from('<12I', table, index*48)
        for j, expected_word in enumerate(expected_words):
            need(desc[j] & (0xf0000000 if j == 1 else 0xffffffff) == expected_word,
                 'Unsupported OSD descriptor')
        address = (desc[1] << 4) & 0xffffffff
        extent = span(address, 7680*1080, 'OSD bitmap')
        need(address % 4096 == 0 and 0x471f5000 <= extent[0] and extent[1] <= 0x4eec0000,
             'OSD bitmap outside captured-profile graphics pool')
        need(not any(overlap(extent, m) for m in memory), 'OSD bitmap overlaps System RAM')
        if enabled:
            need(header == physical+index*48 and bitmap == address, 'OSD hardware/descriptor mismatch')
            need(not any(overlap(extent, a) for a in active), 'Active OSD surfaces overlap')
            active.append(extent)
        else:
            need(bitmap == 0, 'Inactive plane still exposes a hardware bitmap')
        spans.append({'name': 'osd-bitmap-'+str(i), 'kind': 'osd_bitmap',
                      'start': address, 'length': align(extent[1])-address})
    return physical, spans

def parse_lzop(payload, image):
    """Bound lzop framing/checksums; compressed decoding is a separate proof.

    Stored blocks are compared directly. Compressed bytes, output blocks and
    checksums are all bound; this parser never calls them decoded output.
    """
    need(payload.startswith(b'\x89LZO\0\r\n\x1a\n'), 'Expected lzop frame')
    at = 9
    def take(n):
        nonlocal at
        need(at + n <= len(payload), 'Truncated lzop frame')
        result = payload[at:at+n]; at += n
        return result
    def number(n): return int.from_bytes(take(n), 'big')
    version, library, needed = number(2), number(2), number(2)
    need(0x0940 <= version <= 0x1040 and needed <= 0x1040 and library > 0, 'Unsupported lzop version')
    method, level, flags = number(1), number(1), number(4)
    need(method in (1, 2, 3) and level <= 9 and flags & ~0xff00333f == 0,
         'Unsupported lzop method/flags')
    need(not flags & 0x00002000, 'lzop paths are unsupported')
    number(4); number(4); number(4)  # mode and timestamp low/high
    take(number(1))
    header_end = at; header_sum = number(4)
    checksum = zlib.crc32 if flags & 0x1000 else zlib.adler32
    need(checksum(payload[9:header_end]) & 0xffffffff == header_sum, 'Bad lzop header checksum')
    offset, blocks, compressed = 0, 0, 0
    while True:
        size = number(4)
        if not size:
            break
        blocks += 1
        need(blocks <= 128 and size <= 256 * 1024 and offset + size <= len(image), 'Unbounded lzop block')
        stored = number(4)
        need(0 < stored <= size, 'Invalid lzop compressed size')
        output_checks = []
        input_checks = []
        for flag, function in ((1, zlib.adler32), (0x100, zlib.crc32)):
            if flags & flag: output_checks.append((number(4), function))
        if stored < size:
            for flag, function in ((2, zlib.adler32), (0x200, zlib.crc32)):
                if flags & flag: input_checks.append((number(4), function))
        raw = take(stored); expected = image[offset:offset+size]
        for value, function in output_checks:
            need(function(expected) & 0xffffffff == value, 'lzop output checksum/Image mismatch')
        for value, function in input_checks:
            need(function(raw) & 0xffffffff == value, 'lzop compressed checksum mismatch')
        if stored == size:
            need(raw == expected, 'Stored lzop block differs from Image')
        else:
            compressed += 1
        offset += size
    need(at + 4 == len(payload) and offset == len(image) and
         int.from_bytes(payload[at:], 'little') == len(image),
         'Wrong kernel size trailer or incomplete lzop payload')
    return {'blocks': blocks, 'compressed_blocks': compressed,
            'stored_blocks_compared_directly': blocks - compressed,
            'compressed_decoding': 'independently pinned actual ARM replay'}

def single_string(raw, label):
    need(type(raw) is bytes and raw.endswith(b'\0') and raw.count(b'\0') == 1,
         'Expected one DT string: ' + label)
    try:
        value = raw[:-1].decode('ascii')
    except UnicodeError as exc:
        raise ValueError('Non-ASCII DT string') from exc
    need(all(32 <= ord(c) <= 126 for c in value), 'Control byte in DT string')
    return value

def canonical_spans(entries):
    need(len(entries) <= 128, 'Too many source spans')
    ranges = []
    seen = set()
    for e in entries:
        keys(e, {'name', 'kind', 'start', 'length'}, 'protected span')
        need(type(e['name']) is str and re.fullmatch('[a-zA-Z0-9_.:/@-]{1,96}', e['name']) and
             e['name'] not in seen, 'Invalid/duplicate protected span label')
        seen.add(e['name'])
        start, end = span(e['start'], e['length'], e['name'])
        need(end <= 0xffffffff, 'Protected span exceeds loader unsigned-end contract')
        need(start % 4096 == 0 and end % 4096 == 0, 'Protected ranges must cover whole pages')
        ranges.append((start, end, e['name']))
    result = []
    for start, end, name in sorted(ranges):
        if result and start <= result[-1]['start']+result[-1]['length']:
            last = result[-1]
            last['length'] = max(last['start']+last['length'], end)-last['start']
            last['sources'].append(name)
        else:
            result.append({'start': start, 'length': end-start, 'sources': [name]})
    need(len(result) <= 16, 'Protected union exceeds loader capacity')
    return result

def prepare_tree(base, memory_raw, table, log, kernel):
    tree = DT.parse(base); nodes = tree.nodes()
    compatibles = {}
    for path, node in nodes.items():
        if 'device_type' in node.props:
            single_string(node.props['device_type'], 'device_type')
        if 'compatible' in node.props:
            raw = node.props['compatible']
            need(raw and raw.endswith(b'\0'), 'Malformed compatible string list')
            parts = raw[:-1].split(b'\0')
            need(all(parts), 'Empty compatible string')
            for item in parts:
                single_string(item+b'\0', 'compatible')
            compatibles[path] = set(parts)
    need(DT.scalar(tree.root.props.get('#address-cells')) == 1 and
         DT.scalar(tree.root.props.get('#size-cells')) == 1 and
         b'Mediatek,MT53xx' in tree.root.props.get('compatible', b'').split(b'\0'),
         'Wrong base DT profile/cell widths')
    memories = [p for p, n in nodes.items() if n.props.get('device_type') == b'memory\0']
    need(memories == ['/memory@0'] and '/chosen' in nodes, 'Require one canonical memory node/chosen')
    need(nodes['/memory@0'].props.get('status', b'okay\0') in (b'okay\0', b'ok\0'),
         'Disabled/unsupported memory node')
    forbidden_compat = {b'simple-framebuffer', b'owner,mg186-aproc', b'owner,mg186-aproc-ram'}
    need(not any(p.startswith('/owner-aproc') or p.startswith('/framebuffer') or
                 compatibles.get(p, set()) & forbidden_compat for p in nodes),
         'Unexpected APROC/display consumer in mute base DT')
    chosen = nodes['/chosen'].props
    original_chosen = dict(chosen)
    removable = {'linux,initrd-start', 'linux,initrd-end', 'owner,clock-meter-profile',
                 'owner,display-test', 'owner,osd-table', 'owner,mute-profile'}
    need(not any(k.startswith('owner,') and k not in removable for k in chosen),
         'Unknown owner chosen profile')
    args = single_string(chosen.get('bootargs'), 'bootargs').split(' ')
    need(all(args) and all(len(a) <= 512 for a in args), 'Noncanonical/empty boot argument')
    parsed = {}
    for arg in args:
        key, separator, value = arg.partition('=')
        need(re.fullmatch('[A-Za-z0-9_.-]+', key) and key not in parsed, 'Duplicate/invalid boot argument')
        parsed[key] = value if separator else None
    original_args = dict(parsed)
    forbidden = {'nosmp', 'nr_cpus', 'possible_cpus', 'init', 'initrd', 'rd_start',
                 'rd_size', 'mem', 'memmap', 'resume'}
    need(not forbidden & parsed.keys(), 'Conflicting boot policy')
    required = dict(USB_ARGS, vmalloc='384M', maxcpus='1', rdinit='/init',
                    ownerlog=hex(log), initcall_blacklist=BLACKLIST,
                    loglevel='8', initcall_debug=None, clk_ignore_unused=None,
                    no_console_suspend=None)
    for key, value in required.items():
        if key in parsed:
            allowed = {'512mb', '384M'} if key == 'vmalloc' else {value}
            need(parsed[key] in allowed, 'Conflicting base boot argument: ' + key)
        parsed[key] = value
    bootargs = ' '.join(k if v is None else k+'='+v for k, v in parsed.items())
    need(len(bootargs.encode()) < 1024, 'Boot arguments exceed kernel buffer')
    inherited = []
    for index, (start, length) in enumerate(tree.reservations):
        end = span(start, length, 'DT reservation')[1]
        need(not overlap((start, end), kernel), 'DT reservation consumes kernel output')
        inherited.append({'name': 'dt-reserve-'+str(index), 'kind': 'dt',
                          'start': start & ~4095, 'length': align(end)-(start & ~4095)})
    for path, node in nodes.items():
        if path == '/reserved-memory':
            need(DT.scalar(node.props.get('#address-cells')) == 1 and
                 DT.scalar(node.props.get('#size-cells')) == 1 and node.props.get('ranges') == b'',
                 'Unsupported reserved-memory mapping')
        elif path.startswith('/reserved-memory/'):
            need(path.count('/') == 2 and 'reg' in node.props and
                 not {'size', 'alloc-ranges', 'alignment'} & node.props.keys(),
                 'Dynamic/nested reserved-memory is unsupported')
            raw = node.props['reg']
            need(raw and len(raw) % 8 == 0, 'Invalid reserved-memory reg')
            for i, (start, length) in enumerate(struct.iter_unpack('>II', raw)):
                end = span(start, length, path)[1]
                need(not overlap((start, end), kernel), 'Reserved memory consumes kernel output')
                inherited.append({'name': path+':'+str(i), 'kind': 'dt',
                                  'start': start & ~4095, 'length': align(end)-(start & ~4095)})
    for name in removable:
        chosen.pop(name, None)
    chosen.update({'bootargs': bootargs.encode()+b'\0',
                   'owner,mute-profile': b'v505g9-mute-diagnostic-v1\0',
                   'owner,osd-table': struct.pack('>I', table)})
    nodes['/memory@0'].props['reg'] = memory_raw
    for reservation in ((0, 0x01000000), (table & ~4095, 8192), (log, 65536)):
        if reservation not in tree.reservations:
            tree.reservations.append(reservation)
    encoded = tree.encode()
    final = DT.parse(encoded).nodes()
    need(final['/memory@0'].props['reg'] == memory_raw and
         single_string(final['/chosen'].props.get('bootargs'), 'final bootargs') == bootargs and
         final['/chosen'].props['owner,mute-profile'] == b'v505g9-mute-diagnostic-v1\0' and
         not {'linux,initrd-start', 'linux,initrd-end', 'owner,clock-meter-profile',
              'owner,display-test'} & final['/chosen'].props.keys(), 'Final DT policy failed')
    changes = {'removed_chosen_properties': sorted(set(original_chosen)-set(chosen)),
               'changed_or_inserted_chosen_properties': sorted(k for k, v in chosen.items()
                                                              if original_chosen.get(k) != v),
               'inserted_boot_arguments': sorted(set(parsed)-set(original_args)),
               'normalized_boot_arguments': sorted(k for k in parsed if k in original_args and
                                                    parsed[k] != original_args[k]),
               'memory_reg_replaced_with_capture': True}
    return encoded, bootargs, inherited, changes

def assemble_bytes(build, capture, blobs, *, expected_run, expected_boot_id,
                   expected_tag, now, rehearsal=False):
    """Derive bytes and captured consistency only; no input can assert readiness."""
    keys(build, {'schema', 'boot_id', 'run', 'usb_trial', 'artifacts', 'decompressor'}, 'build')
    keys(capture, {'schema', 'kind', 'boot_id', 'run', 'usb_trial', 'tag', 'captured_at',
                   'expires_at', 'artifacts', 'ram_before', 'ram_after',
                   'registers_before', 'registers_after', 'supplemental_spans'}, 'capture')
    need(build['schema'] == 'mg186-mute-build-v1' and capture['schema'] == 'mg186-mute-capture-v1',
         'Unsupported package schema')
    for value in (expected_run, expected_tag, capture['usb_trial']):
        need(type(value) is str and re.fullmatch('[0-9a-f]{32}', value), 'Invalid explicit run/tag/USB identity')
    need(type(expected_boot_id) is str and re.fullmatch('[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}', expected_boot_id),
         'Invalid explicit boot identity')
    need(build['boot_id'] == capture['boot_id'] == expected_boot_id and
         build['run'] == capture['run'] == expected_run and capture['tag'] == expected_tag and
         build['usb_trial'] == capture['usb_trial'], 'Mixed capture/build/run identity')
    start, end = capture['captured_at'], capture['expires_at']
    uint(start, 'capture time', (1 << 63)-1); uint(end, 'expiry time', (1 << 63)-1)
    uint(now, 'current time', (1 << 63)-1)
    need(0 < end-start <= 300, 'Invalid capture validity interval')
    need(type(rehearsal) is bool and capture['kind'] == ('rehearsal' if rehearsal else 'captured'),
         'Rehearsal inputs require explicit rehearsal mode')
    need(rehearsal or start <= now <= end, 'Capture expired or is from the future')
    keys(blobs, BUILD_KEYS | CAPTURE_KEYS, 'byte inputs')
    artifact_bytes(build['artifacts'], BUILD_KEYS, blobs)
    artifact_bytes(capture['artifacts'], CAPTURE_KEYS, blobs)
    receipt = RAM.validate_capture(capture['ram_before'], capture['ram_after'],
        expected_boot_id=expected_boot_id, expected_tag=expected_tag,
        cached_bytes=blobs['ram_cached'], uncached_bytes=blobs['ram_uncached'])
    log = int(receipt['physical'], 16)
    need(blobs['usb_marker'] == capture['usb_trial'].encode()+b'\n', 'Wrong raw USB marker')
    memory = memory_ranges(blobs['memory_reg'])
    log_span = (log, log+65536)
    need(contains(memory, log_span), 'Logger is outside captured System RAM')
    kernel, _ = inspect_kernel(build, blobs)
    need(contains(memory, kernel), 'Kernel output is outside captured System RAM')
    compressed, lzo = inspect_decompressor(build, blobs, log)
    table, osd = captured_osd(capture, blobs, memory)
    dtb, bootargs, inherited, changes = prepare_tree(blobs['base_dtb'], blobs['memory_reg'], table, log, kernel)
    extra = capture['supplemental_spans']
    need(type(extra) is list and len(extra) <= 32, 'Supplemental inventory must be bounded')
    for e in extra:
        need(type(e) is dict and e.get('kind') in ('audio', 'module', 'other'), 'Invalid supplemental kind')
    sources = [{'name': 'fixed-low-boot-kernel', 'kind': 'fixed', 'start': 0, 'length': 0x10000000}]
    sources += osd + inherited + extra
    protected = canonical_spans(sources)
    for entry in sources[1:]:
        region = span(entry['start'], entry['length'], entry['name'])
        need(not overlap(log_span, region), 'Logger overlaps protected span: '+entry['name'])
        if entry['kind'] != 'dt':
            need(not overlap(kernel, region), 'Kernel overlaps protected span: '+entry['name'])
    # A supplied live audio/module exclusion must also survive subsequent owner
    # allocation. This preserves only the supplied inventory, not its physical
    # provenance or completeness, and does not stop an external bus agent.
    final_tree = DT.parse(dtb)
    added = []
    for entry in extra:
        reservation = (entry['start'], entry['length'])
        if reservation not in final_tree.reservations:
            final_tree.reservations.append(reservation)
            added.append({'name': entry['name'], 'start': entry['start'], 'length': entry['length']})
    expected_nodes = {p: dict(n.props) for p, n in final_tree.nodes().items()}
    expected_reservations = list(final_tree.reservations)
    dtb = final_tree.encode()
    changes['supplemental_reservations_added'] = added
    final_tree = DT.parse(dtb)
    final_nodes = final_tree.nodes()
    need({p: dict(n.props) for p, n in final_nodes.items()} == expected_nodes and
         final_tree.reservations == expected_reservations,
         'Final serializer changed DT semantics')
    need(final_nodes['/memory@0'].props['reg'] == blobs['memory_reg'] and
         single_string(final_nodes['/chosen'].props.get('bootargs'), 'final bootargs') == bootargs and
         final_nodes['/chosen'].props['owner,mute-profile'] == b'v505g9-mute-diagnostic-v1\0',
         'Final serialized tree changed critical properties')
    required_reservations = {(0, 0x01000000), (table & ~4095, 8192), (log, 65536)}
    required_reservations.update((e['start'], e['length']) for e in extra)
    need(required_reservations <= set(final_tree.reservations), 'Final DT lost required reservations')
    result = blobs['zimage'] + dtb
    runtime_end = align(compressed['_end'], 8)+4096+align(len(dtb), 8)+65536
    shim_end = align(len(result))+128
    need(max(runtime_end, shim_end) <= STAGE_BYTES, 'Package/runtime exceeds exact4MiB staging')
    report = {'schema': 'mg186-mute-package-v1', 'status': 'OFFLINE_REHEARSAL' if rehearsal else 'OFFLINE_CAPTURE_CONSISTENT',
        'run': expected_run, 'boot_id': expected_boot_id, 'tag': expected_tag,
        'usb_trial': capture['usb_trial'], 'sha256': sha(result), 'bytes': len(result),
        'dtb_sha256': sha(dtb), 'DTB_offset': len(blobs['zimage']), 'bootargs': bootargs,
        'DT_changes': changes,
        'artifact_hashes': {name: sha(value) for name, value in sorted(blobs.items())},
        'ram_receipt': receipt, 'protected_sources': sources, 'protected_spans': protected,
        'loader_profile': 'mg186-mute-lowlog-v1', 'loader_dtb_phys': 0,
        'loader_protected_pairs': [value for e in protected for value in (e['start'], e['length'])],
        'stage_bytes': STAGE_BYTES, 'decompressor_runtime_end': runtime_end,
        'shim_end': shim_end, 'required_stage_footprint': max(runtime_end, shim_end),
        'lzo_framing': lzo, 'decompression_proof_sha256': sha(blobs['replay']),
        'protected_inventory_complete': False, 'live_review_pending': True,
        'layout_and_exclusive_lifetime_verified': False, 'physical_retention_verified': False,
        'hardware_access': False, 'launch_ready': False,
        'limits': ['SHA pins require independent review; a self-generated pin is not code approval.',
                   'This assembler does not verify156-case mute/backend behavior, absence of linked initializers, or that config/symbol files were generated from thisImage; an independently reviewed exact build pin must establish those.',
                   'Compressed LZO behavior belongs to the independently pinned actual-ARM replay, not this framing parser.',
                   'Captured timestamps/bytes do not establish present device state or exclusive module lifetime.',
                   'Supplemental audio/module inventory is not claimed complete.',
                   'DT reservations preserve the supplied spans for owner allocation; they establish neither current ownership nor external-agent quiescence.',
                   'The future loader must validate its own actual4MiB allocation before any copy; arm=0 staging is not reused.',
                   'No loader binary, watchdog arm, handoff or acoustic mute approval is issued.']}
    return result, report

def read_regular(path, limit=MAX_FILE):
    need(hasattr(os, 'O_NOFOLLOW') and hasattr(os, 'O_NONBLOCK'), 'Safe local file flags unavailable')
    descriptor = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    try:
        info = os.fstat(descriptor)
        need(stat.S_ISREG(info.st_mode) and 0 < info.st_size <= limit,
             'Expected bounded regular input: '+str(path))
        parts, total = [], 0
        while total <= info.st_size:
            part = os.read(descriptor, min(65536, info.st_size+1-total))
            if not part:
                break
            parts.append(part); total += len(part)
        raw = b''.join(parts)
        identity = lambda s: (s.st_dev, s.st_ino, s.st_size, s.st_mtime_ns)
        need(identity(info) == identity(os.fstat(descriptor)) == identity(path.lstat()) and
             len(raw) == info.st_size, 'Input changed while reading')
        return raw
    finally:
        os.close(descriptor)

def read_manifest(path, expected):
    raw = read_regular(path, 1024*1024)
    need(sha(raw) == digest(expected), 'Independent JSON pin differs')
    return strict_json(raw)

def read_artifacts(record, directory, names):
    keys(record['artifacts'], names, 'artifact inventory')
    result = {}
    for name, item in record['artifacts'].items():
        keys(item, {'path', 'bytes', 'sha256'}, name)
        need(type(item['path']) is str, 'Invalid input path')
        relative = Path(item['path'])
        need(not relative.is_absolute() and relative.parts and
             all(p not in ('.', '..') for p in relative.parts), 'Unsafe relative input')
        path = directory
        for part in relative.parts:
            path = path/part
            need(not path.is_symlink(), 'Symlink input path refused')
        result[name] = read_regular(path)
    return result

def publish(output, package, report):
    # mkdir rejects existing and dangling-symlink paths without resolving them.
    output.mkdir(mode=0o700)
    with (output/'zImage-mute').open('xb') as stream:
        stream.write(package)
    with (output/'package.json').open('x') as stream:
        json.dump(report, stream, indent=2, sort_keys=True); stream.write('\n')

def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('build', 'capture', 'output'):
        p.add_argument('--'+name, type=Path, required=True)
    for name in ('build-sha256', 'capture-sha256', 'run', 'boot-id', 'tag'):
        p.add_argument('--'+name, required=True)
    p.add_argument('--rehearsal', action='store_true')
    a = p.parse_args()
    try:
        build = read_manifest(a.build, a.build_sha256)
        capture = read_manifest(a.capture, a.capture_sha256)
        blobs = read_artifacts(build, a.build.parent, BUILD_KEYS)
        blobs.update(read_artifacts(capture, a.capture.parent, CAPTURE_KEYS))
        package, report = assemble_bytes(build, capture, blobs, expected_run=a.run,
            expected_boot_id=a.boot_id, expected_tag=a.tag, now=int(time.time()), rehearsal=a.rehearsal)
        report['build_binding_sha256'] = a.build_sha256
        report['capture_binding_sha256'] = a.capture_sha256
        publish(a.output, package, report)
    except (OSError, ValueError, KeyError, TypeError, struct.error) as exc:
        p.exit(1, 'Refused: '+str(exc)+'\n')
    print(report['status']+': '+report['sha256']+'; launch_ready=false')

if __name__ == '__main__':
    main()
