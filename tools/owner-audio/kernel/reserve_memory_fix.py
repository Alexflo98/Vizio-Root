#!/usr/bin/env python3
"""Fix failed no-map allocation publication in the pinned 3.18 source tree.

Explicit offline source edit only. No build or device access. Keep a baseline.
"""
import argparse
import hashlib
from pathlib import Path

SOURCE = 'drivers/of/of_reserved_mem.c'
ORIGINAL_SHA = '1f96772f2ca7e2e4eaa62185886c4ae497f493c891f9908279166e1858b7a718'
REPLACEMENTS = (
    (b'\tphys_addr_t base = __memblock_alloc_base(size, align, end);\n',
     b'\tphys_addr_t base;\n\tint ret;\n\n'
     b'\t/* Do not publish a reservation until no-map removal succeeds. */\n'
     b'\t*res_base = 0;\n'
     b'\tbase = __memblock_alloc_base(size, align, end);\n'),
    (b'\t*res_base = base;\n\tif (nomap)\n\t\treturn memblock_remove(base, size);\n\treturn 0;\n',
     b'\tif (nomap) {\n\t\tret = memblock_remove(base, size);\n'
     b'\t\tif (ret) {\n\t\t\tmemblock_free(base, size);\n\t\t\treturn ret;\n\t\t}\n\t}\n'
     b'\t*res_base = base;\n\treturn 0;\n'),
)


def patched(data):
    original = data
    for old, new in REPLACEMENTS:
        if new in original:
            if original.count(new) != 1:
                raise ValueError('duplicate reservation fix')
            original = original.replace(new, old)
    if hashlib.sha256(original).hexdigest() != ORIGINAL_SHA:
        raise ValueError('source differs from the pinned owner kernel')
    result = original
    for old, new in REPLACEMENTS:
        if result.count(old) != 1:
            raise ValueError('reservation fix anchor is not unique')
        result = result.replace(old, new)
    # Reject partial installations rather than silently accepting an interrupted
    # edit. The output is a complete byte-exact source file on every success.
    if data not in (original, result):
        raise ValueError('partial reservation fix')
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tree', type=Path)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    path = args.tree / SOURCE
    try:
        old = path.read_bytes()
        result = patched(old)
        if not args.check and old != result:
            path.write_bytes(result)
    except (OSError, ValueError) as exc:
        parser.exit(1, str(exc) + '\n')
    print(('Checked ' if args.check else 'Installed ') + str(path))


if __name__ == '__main__':
    main()
