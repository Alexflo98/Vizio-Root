#!/usr/bin/env python3
"""Decode one saved diagnostic receipt offline. No transport or hardware access.

The caller must bind this file to the intended loaded module and completed run.
Matching a run string here does not authenticate its origin or the module hash.
"""
import argparse
import json
import os
from pathlib import Path
import re
import stat
import struct

FORMAT = 'MG186-AUDIO-METADATA-DIAG-1'
PROFILE = 'mg186-audio-metadata-diag-v1'
KEYS = set('format profile run status stage errno reference captured different first second readiness mmio'.split())
HEX_RUN = re.compile(r'[0-9a-f]{32}\Z')
HEX_SAMPLE = re.compile(r'[0-9a-f]{168}\Z')


def require(condition, message):
    if not condition:
        raise ValueError(message)


def decode_snapshot(text):
    require(HEX_SAMPLE.fullmatch(text), 'Snapshot must be exactly 84 lowercase-hex bytes')
    words = struct.unpack('<21I', bytes.fromhex(text))
    return dict(raw_hex=text, fbm_row=list(words[:10]), audio_cache=list(words[10:13]),
                aproc_map=list(words[13:20]), component_anchor=words[20])


def decode_receipt(raw, expected_run):
    require(HEX_RUN.fullmatch(expected_run), 'Expected run must be 32 lowercase hex characters')
    require(0 < len(raw) <= 768, 'Missing or oversized receipt')
    text = raw.decode('ascii')
    if text.endswith('\n'):
        text = text[:-1]
    require(text and '\n' not in text and '\r' not in text and '\t' not in text,
            'Expected one canonical receipt line')
    fields = {}
    for token in text.split(' '):
        require(token.count('=') == 1, 'Malformed field')
        key, value = token.split('=', 1)
        require(key not in fields and key in KEYS and value, 'Duplicate, unknown or empty field')
        fields[key] = value
    require(set(fields) == KEYS, 'Incomplete receipt')
    require(fields['format'] == FORMAT and fields['profile'] == PROFILE, 'Wrong diagnostic schema')
    require(fields['run'] == expected_run, 'Stale or invalid run identity')
    require(fields['readiness'] == '0' and fields['mmio'] == 'none', 'Unexpected scope')

    status, stage, reference = (fields[k] for k in ('status', 'stage', 'reference'))
    require(status in ('PASS', 'FAIL'), 'Unfinished or invalid result')
    snapshots = None
    different = None
    if status == 'PASS':
        require(stage == 'complete' and fields['errno'] == '0' and reference == 'released'
                and fields['captured'] == '1', 'Inconsistent successful receipt')
        require(fields['different'] in ('0', '1'), 'Invalid comparison flag')
        first, second = (decode_snapshot(fields[k]) for k in ('first', 'second'))
        different = fields['different'] == '1'
        require(different == (first['raw_hex'] != second['raw_hex']), 'Comparison flag does not match snapshots')
        snapshots = dict(first=first, second=second)
        errno = 0
    else:
        require(stage in ('admission', 'pin', 'profile', 'capture'), 'Unknown failure stage')
        require(re.fullmatch(r'-[1-9][0-9]{0,3}', fields['errno']), 'Expected negative kernel errno')
        errno = int(fields['errno'])
        require(-4095 <= errno < 0, 'Kernel errno out of range')
        require(reference == ('none' if stage in ('admission', 'pin') else 'released'),
                'Reference cleanup inconsistent with stage')
        require(fields['captured'] == '0' and fields['different'] == '-1'
                and fields['first'] == fields['second'] == 'none', 'Failure contains apparent capture')

    return dict(format='MG186-AUDIO-METADATA-DECODED-1', run=expected_run,
                acquisition_succeeded=status == 'PASS', stage=stage, errno=errno,
                reference=reference, different=different, snapshots=snapshots,
                readiness=False, allocation_binding_proved=False, hardware_access=False,
                origin_authenticated=False,
                interpretation='Raw little-endian words only; equality proves no atomicity or lifetime.')


def read_receipt(path):
    fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW)
    try:
        info = os.fstat(fd)
        require(stat.S_ISREG(info.st_mode) and 0 < info.st_size <= 768,
                'Receipt must be a bounded, saved regular file')
        raw = os.read(fd, 769)
        require(len(raw) == info.st_size, 'Receipt file changed or short read')
        return raw
    finally:
        os.close(fd)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('receipt', type=Path)
    parser.add_argument('--run', required=True)
    args = parser.parse_args()
    try:
        result = decode_receipt(read_receipt(args.receipt), args.run)
    except (OSError, ValueError) as error:
        parser.exit(2, 'Invalid receipt: %s\n' % error)
    print(json.dumps(result, indent=2, sort_keys=True))


if __name__ == '__main__':
    main()
