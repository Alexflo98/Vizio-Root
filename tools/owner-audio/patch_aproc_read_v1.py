#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Create an offline owner-read-v1 payload from one exact owner-supplied image.

Only the existing 64-byte type1/command1 callback is replaced. The replacement
is assembled from aproc_read_v1.S. No vendor payload, device access, deployment
or default boot integration is provided. The result requires a matching owner
host: it is incompatible with the factory four-word read wrapper.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct

INPUT_BYTES = 578048
INPUT_SHA256 = "b8d34df5271e52eb534ede4355a61ca41b2fa17ea837a3fe0805e5dfcfe8b598"
OUTPUT_SHA256 = "48110e60c4780012b0cc3476c86a1cafde65fd2938c3c9b96accddcfe81eb30f"
PATCH_OFFSET = 0xd70c
ORIGINAL_CALLBACK_SHA256 = "92913a702583ef47a66688a835bcf8ecefc4f004207bff5f1d1473deeb9126a0"
MAILBOX_HELPER_SHA256 = "70258c90708ab674c516dd4a7e918f6e1bf2e0cf11622484adc845235bc4c2b3"
# Owner-written code, independently assembled from the adjacent .S source.
PATCH = bytes.fromhex(
    "e4079fe570402de9380090e90300a0e30010a0e3d2caffeb9a1f07ee001094e5"
    "0400a0e3cecaffeb0000a0e39a0f07ee0510a0e10300a0e37040bde8c8caffea"
)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def patch_payload(data):
    """Return a separate patched image; unsupported inputs are never modified."""
    if len(data) != INPUT_BYTES or sha(data) != INPUT_SHA256:
        raise ValueError("Unsupported prepared payload size or SHA-256")
    if len(PATCH) != 64 or sha(data[PATCH_OFFSET:PATCH_OFFSET+64]) != ORIGINAL_CALLBACK_SHA256:
        raise ValueError("Callback boundary does not match the pinned image")
    if struct.unpack_from('<I', data, 0xdef8)[0] != 0x9dd9c:
        raise ValueError("Command-record literal does not match")
    if sha(data[0x270:0x294]) != MAILBOX_HELPER_SHA256 or struct.unpack_from('<I', data, 0x2b8)[0] != 0xf0008000:
        raise ValueError("Transitive mailbox helper does not match")
    result = bytes(data[:PATCH_OFFSET]) + PATCH + bytes(data[PATCH_OFFSET+64:])
    if sha(result) != OUTPUT_SHA256:
        raise ValueError("Patched output does not match the reviewed artifact")
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--payload', type=Path, required=True,
                        help='Matching prepared image, not the firmware container')
    parser.add_argument('--output', type=Path, required=True,
                        help='New local file; parent must exist, never overwritten')
    args = parser.parse_args(argv)
    if args.output.exists() or args.output.is_symlink():
        parser.error('Output already exists; choose a new file')
    if not args.payload.is_file() or args.payload.stat().st_size != INPUT_BYTES:
        parser.error('Expected a regular 578048-byte prepared payload')
    with args.payload.open('rb') as source:
        data = source.read(INPUT_BYTES+1)
    try:
        result = patch_payload(data)
    except ValueError as error:
        parser.error(str(error))
    # Exclusive creation also rejects an output created after the initial check.
    with args.output.open('xb') as output:
        output.write(result)
    print(json.dumps(dict(protocol='owner-aproc-read-v1', input_sha256=INPUT_SHA256,
        output_sha256=sha(result), patch_offset=hex(PATCH_OFFSET), patch_bytes=len(PATCH),
        patch_sha256=sha(PATCH), hardware_access=False, deployment_ready=False,
        response_words=['cookie', 'value'],
        factory_four_word_reader_compatible=False), indent=2))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
