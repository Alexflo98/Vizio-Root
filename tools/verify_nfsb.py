#!/usr/bin/env python3
"""Read-only NFSB header verification for the one documented MG186 kernel.

Uses only the public verification key embedded in an owner-supplied kernel.
Does not decrypt, sign, modify, upload, or flash anything. A valid header does
not prove its filesystem data or verity tree is intact or that it will boot.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct

KERNEL_SHA256 = "5ff340ee26c17dec7c5e44fa598b277dae9502b4369575c808a66691b80e7883"
BASE = 0xC0008000


def public_key(kernel):
    if hashlib.sha256(kernel).hexdigest() != KERNEL_SHA256:
        raise ValueError("Unsupported kernel hash; these offsets are build-specific")
    values = []
    for address in (0xC0008EB4, 0xC0008EBC):
        pointer = struct.unpack_from("<I", kernel, address - BASE)[0]
        offset = pointer - BASE
        if not 0 <= offset <= len(kernel) - 128:
            raise ValueError("Public-key pointer outside kernel")
        values.append(int.from_bytes(kernel[offset:offset + 128], "big"))
    exponent, modulus = values
    if exponent != 3 or modulus.bit_length() != 1024:
        raise ValueError("Unexpected public-key parameters")
    return exponent, modulus


def verify_header(header, exponent, modulus):
    if len(header) < 0x1B0 or header[:4] != b"NFSB" or header[4] != 3:
        raise ValueError("Expected an NFSB version-3 header at file offset zero")
    digest = hashlib.sha256(header[:0xB0]).digest()
    signature = int.from_bytes(header[0xB0:0x1B0], "big")
    return pow(signature, exponent, modulus) == int.from_bytes(digest, "big")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kernel", type=Path, required=True,
                        help="Matching decompressed ARM kernel, not a partition or uImage")
    parser.add_argument("images", type=Path, nargs="+", help="Owner-supplied NFSB partition payloads")
    args = parser.parse_args()
    try:
        exponent, modulus = public_key(args.kernel.read_bytes())
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    failed = False
    for path in args.images:
        try:
            with path.open("rb") as stream:
                header = stream.read(0x1B0)
            valid = verify_header(header, exponent, modulus)
            result = {"file": str(path), "header_signature_valid": valid,
                      "rsa_modulus_bits": modulus.bit_length(), "public_exponent": exponent}
            failed |= not valid
        except (OSError, ValueError) as exc:
            result = {"file": str(path), "error": str(exc)}
            failed = True
        print(json.dumps(result))
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
