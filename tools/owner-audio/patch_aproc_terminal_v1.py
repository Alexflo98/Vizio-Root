#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Package one pinned offline APROC terminal extension and its matching base.

This adds only the command3 branch to the existing owner-read-v1 base. The
extension is a separate, explicitly addressed staging artifact; it is never
appended across the firmware's shared regions. No TV, staging backend, boot
integration or hardware-readiness claim is provided. The old host reader's
full-image binding deliberately rejects the combined base.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import stat
import struct

INPUT_BASE_BYTES = 578048
INPUT_BASE_SHA256 = "48110e60c4780012b0cc3476c86a1cafde65fd2938c3c9b96accddcfe81eb30f"
OUTPUT_BASE_SHA256 = "d1e95ed00fef67a265a5ffda8b5b29b32695c5c369501dcd86d0adde6ecf69de"
PATCH_OFFSET = 0xd760
PATCH = struct.pack('<I', 0xea5fca26)
EXTENSION_BYTES = 0x20000
# Exact guarded resident artifact, independently checked with the combined base.
EXTENSION_SHA256 = "7d6a730b0bb7af41255a51e1892dd89fcc9cf09b5b2d928b11a7b97031be5e9d"
ENTRY_ADDRESS = 0x01800000
EXTENSION_ARENA_OFFSET = 0x01841000
OWNER_ARENA_BYTES = 0x02000000
FACTORY_POOL_BYTES = 0x01047c00
BASE_OUTPUT_NAME = 'aproc-owner-terminal-v1.bin'
EXTENSION_OUTPUT_NAME = 'aproc-terminal-extension-v1.bin'
PROFILE_OUTPUT_NAME = 'compound-profile.json'

PINNED_BASE_REGIONS = (
    ('mailbox helper', 0x270, 0x294, '70258c90708ab674c516dd4a7e918f6e1bf2e0cf11622484adc845235bc4c2b3'),
    ('mailbox literal', 0x2b8, 0x2bc, 'fc2c918fb9901638a7fd96d84ea1c24d7fd8b0b94a8b31ac31a48bd509e148c3'),
    ('read callback', 0xd70c, 0xd74c, '16bab6b17953d452c9a4a400be50e9f796af0bff147ca4c8e27733d15a6c575c'),
    ('command3 slot and neighbor', 0xd760, 0xd768, '3e63fd86284d4f366713766768bffb3b9de240a29f16077d59fb8833734eb877'),
    ('command3 table row', 0x806f4, 0x80708, '8bf4b5bbd79ee4953de485db1a2efaefa65a12d53c54069d5a60ca1a25ec4505'),
)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def canonical(data):
    return json.dumps(data, sort_keys=True, separators=(',', ':'), ensure_ascii=True).encode('ascii')


def patch_base(data):
    """Return a new base image; checks remain active under optimized Python."""
    data = bytes(data)
    if len(data) != INPUT_BASE_BYTES or sha(data) != INPUT_BASE_SHA256:
        raise ValueError('Unsupported owner-read-v1 base size or SHA-256')
    for name, start, end, digest in PINNED_BASE_REGIONS:
        if sha(data[start:end]) != digest:
            raise ValueError('Pinned base region does not match: ' + name)
    if struct.unpack_from('<5I', data, 0x806f4) != (1, 3, 0, 0, PATCH_OFFSET):
        raise ValueError('Unsupported command3 dispatch row')
    if struct.unpack_from('<I', data, 0xdef8)[0] != 0x9dd9c:
        raise ValueError('Unsupported command-record literal')
    if struct.unpack_from('<2I', data, PATCH_OFFSET) != (0xe12fff1e, 0xe12fff1e):
        raise ValueError('Unsupported command3 callback boundary')
    result = data[:PATCH_OFFSET] + PATCH + data[PATCH_OFFSET+4:]
    if sha(result) != OUTPUT_BASE_SHA256:
        raise ValueError('Combined base differs from the reviewed artifact')
    return result


def build_bundle(base, extension):
    """Validate both complete inputs before returning any publication material."""
    patched = patch_base(base)
    extension = bytes(extension)
    if len(extension) != EXTENSION_BYTES:
        raise ValueError('Expected a complete 131072-byte terminal extension')
    if EXTENSION_SHA256 is None:
        raise ValueError('Terminal extension profile is not yet finalized')
    if sha(extension) != EXTENSION_SHA256:
        raise ValueError('Unsupported terminal extension SHA-256')
    # These declared data/gap/stack spans start zero; runtime entry explicitly
    # initializes its mutable state as well. Code/rodata is separately pinned.
    if any(extension[0x10000:]):
        raise ValueError('Terminal mutable/reserved/stack initialization differs')
    if not (FACTORY_POOL_BYTES <= EXTENSION_ARENA_OFFSET and
            EXTENSION_ARENA_OFFSET + EXTENSION_BYTES <= OWNER_ARENA_BYTES):
        raise ValueError('Invalid declared extension suballocation')
    profile = dict(
        schema_version=1, protocol='owner-aproc-terminal-v1',
        base=dict(filename=BASE_OUTPUT_NAME, bytes=len(patched), sha256=sha(patched),
                  source_sha256=INPUT_BASE_SHA256, changed_offset=PATCH_OFFSET, changed_bytes=4),
        extension=dict(filename=EXTENSION_OUTPUT_NAME, bytes=len(extension), sha256=sha(extension),
            entry_APROC_address=ENTRY_ADDRESS, APROC_span=[ENTRY_ADDRESS, ENTRY_ADDRESS+EXTENSION_BYTES],
            host_arena_offset_span=[EXTENSION_ARENA_OFFSET, EXTENSION_ARENA_OFFSET+EXTENSION_BYTES],
            code_rodata_span=[0x01800000, 0x01810000],
            mutable_data_span=[0x01810000, 0x01811000],
            reserved_unused_span=[0x01811000, 0x0181e000],
            stack_span=[0x0181e000, 0x01820000], initial_SP=0x01820000,
            all_mutable_reserved_stack_bytes_initially_zero=True),
        layout=dict(owner_arena_bytes=OWNER_ARENA_BYTES, factory_pool_bytes=FACTORY_POOL_BYTES,
            base_image_arena_offset=0x41000, separate_extension_staging_required=True,
            physical_addressability_and_visibility_verified=False),
        command=dict(header=0x103, type=1, command=3, record_APROC_address=0x9dd9c,
            arg1='per-lane poll budget 1..1024', arg2='fresh nonzero cookie',
            firmware_callback_argument_is_record_pointer=False),
        reply=dict(cookie_word=3, status_word=4, status_encoding='signed 32-bit lane result',
            zero_status='all selected request bits observed clear; not physical drain',
            invalid_request_status=-1, zero_cookie_has_no_commit=True,
            terminal=True, reply_does_not_authorize_another_request=True,
            enclosing_IRQ_source_ACK_reached=False, rich_RAM_report_host_visibility_verified=False),
        ownership=dict(exclude_both_request_streams_and_raw_clients=True,
            shared_cookie_history_required=True, retain_after_every_submission=True,
            retain_on_success_error_timeout=True, no_auto_retry=True, no_auto_release=True,
            independent_hold_reset_recovery_contract_required=True),
        binding=dict(current_owner_read_v1_host_compatible=False,
            combined_host_and_terminal_profile_required=True,
            actual_running_base_and_extension_and_lease_must_be_verified=True,
            profile_hash_alone_is_not_a_hardware_binding=True),
        scope=dict(offline_development_artifact=True, TV_access=False,
            staging_backend_implemented=False, deployment_ready=False,
            physical_mute_stop_clock_or_audio_verified=False))
    profile['profile_sha256'] = sha(canonical(profile))
    return patched, extension, profile


def write_bundle(base, extension, output_dir):
    """Create one new directory; leave incomplete output on any IO failure.

    No existing path is replaced. Both binaries are closed before an exclusive
    temporary profile is linked atomically to its final name. Only a complete,
    validated profile plus matching binary hashes identifies a finished bundle.
    An interrupted directory is retained for diagnosis, never retried in place.
    """
    patched, extension, profile = build_bundle(base, extension)
    output_dir = Path(output_dir)
    output_dir.mkdir()  # Exclusive: also refuses existing/dangling symlinks.
    for name, data in ((BASE_OUTPUT_NAME, patched), (EXTENSION_OUTPUT_NAME, extension)):
        with (output_dir / name).open('xb') as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
    temporary = output_dir / ('.' + PROFILE_OUTPUT_NAME + '.tmp')
    with temporary.open('xb') as stream:
        stream.write(canonical(profile) + b'\n')
        stream.flush()
        os.fsync(stream.fileno())
    os.link(temporary, output_dir / PROFILE_OUTPUT_NAME)
    temporary.unlink()
    return profile


def _read_input(path, size, label):
    message = 'Expected a regular nonsymlink %d-byte %s' % (size, label)
    if path.is_symlink():
        raise ValueError(message)
    # Descriptor checks bind type/size to the file actually opened. NOFOLLOW
    # rejects a swapped symlink; NONBLOCK prevents a substituted FIFO from
    # blocking before fstat can reject it. Supported hosts are POSIX systems.
    descriptor = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    try:
        opened = os.fstat(descriptor)
        if not stat.S_ISREG(opened.st_mode) or opened.st_size != size:
            raise ValueError(message)
        parts = []
        remaining = size+1
        while remaining:
            part = os.read(descriptor, remaining)
            if not part:
                break
            parts.append(part)
            remaining -= len(part)
        return b''.join(parts)
    finally:
        os.close(descriptor)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input-base', type=Path, required=True)
    parser.add_argument('--extension', type=Path, required=True)
    parser.add_argument('--output-dir', type=Path, required=True,
                        help='New local directory; parent must exist; incomplete output is retained')
    args = parser.parse_args(argv)
    try:
        if args.output_dir.exists() or args.output_dir.is_symlink():
            raise ValueError('Output already exists; choose a new directory')
        base = _read_input(args.input_base, INPUT_BASE_BYTES, 'owner-read-v1 base')
        extension = _read_input(args.extension, EXTENSION_BYTES, 'terminal extension')
        profile = write_bundle(base, extension, args.output_dir)
    except (ValueError, OSError) as error:
        parser.error(str(error))
    print(json.dumps(dict(protocol=profile['protocol'], profile_sha256=profile['profile_sha256'],
                          output_dir=str(args.output_dir), hardware_access=False,
                          deployment_ready=False), indent=2))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
