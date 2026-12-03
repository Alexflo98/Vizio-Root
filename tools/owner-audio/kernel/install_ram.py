#!/usr/bin/env python3
"""Install explicit owner RAM APIs and the no-map fix into a pinned kernel tree.

Offline source edit only. Preflight every destination and preserve a baseline.
"""
import argparse
import hashlib
from pathlib import Path
import reserve_memory_fix as fix

ROOT = Path(__file__).resolve().parent
SUFFIX = b'\n/* Explicit owner APROC RAM claim; no automatic hardware action. */\n#include "aproc_ram_owner.inc"\n'
MAKE_SHA = '1b72039f1e331d641e37cf67ee186c3450da072385a40010dc195b5a87033f90'
MAKE_SUFFIX = b'\n# Keep registration separate from the reserved-memory table walker.\nobj-$(CONFIG_OF_RESERVED_MEM) += owner_aproc_ram_init.o\n'
RETAINED_SUFFIX = b'\n/* Explicit fixed retained APROC RAM claim; no cold initialization. */\n#include "aproc_retained_ram_owner.inc"\n'
RETAINED_MAKE_SUFFIX = b'\n# Opt-in fixed retained pool; separate from cold RAM registration.\nobj-$(CONFIG_OF_RESERVED_MEM) += owner_aproc_retained_ram_init.o\n'


def install(tree, check=False, retained=False):
    source = tree / fix.SOURCE
    data = source.read_bytes()
    had_retained = data.endswith(RETAINED_SUFFIX)
    if had_retained:
        if not retained:
            raise ValueError('retained installation requires explicit --retained; refusing downgrade')
        data = data[:-len(RETAINED_SUFFIX)]
        if not data.endswith(SUFFIX):
            raise ValueError('partial retained source installation')
    base = data[:-len(SUFFIX)] if data.endswith(SUFFIX) else data
    fixed = fix.patched(base)
    makefile = source.parent / 'Makefile'
    make = makefile.read_bytes()
    make_retained = make.endswith(RETAINED_MAKE_SUFFIX)
    if make_retained != had_retained:
        raise ValueError('partial retained source/Makefile installation')
    if make_retained:
        make = make[:-len(RETAINED_MAKE_SUFFIX)]
    original_make = make[:-len(MAKE_SUFFIX)] if make.endswith(MAKE_SUFFIX) else make
    if hashlib.sha256(original_make).hexdigest() != MAKE_SHA:
        raise ValueError('source differs from pinned drivers/of/Makefile')
    writes = {source: fixed + SUFFIX,
              makefile: original_make + MAKE_SUFFIX,
              source.parent / 'aproc_ram_owner.inc': (ROOT / 'aproc_ram_owner.inc').read_bytes(),
              source.parent / 'owner_aproc_ram_init.c': (ROOT / 'owner_aproc_ram_init.c').read_bytes(),
              tree / 'include/linux/owner_aproc_ram.h': (ROOT / 'owner_aproc_ram.h').read_bytes()}
    if retained:
        writes[source] += RETAINED_SUFFIX
        writes[makefile] += RETAINED_MAKE_SUFFIX
        writes.update({
            source.parent / 'aproc_retained_ram_owner.inc': (ROOT / 'aproc_retained_ram_owner.inc').read_bytes(),
            source.parent / 'owner_aproc_retained_ram_init.c': (ROOT / 'owner_aproc_retained_ram_init.c').read_bytes(),
            tree / 'include/linux/owner_aproc_retained_ram.h': (ROOT / 'owner_aproc_retained_ram.h').read_bytes(),
        })
    for path, content in writes.items():
        if path not in (source, makefile) and path.exists() and path.read_bytes() != content:
            raise ValueError('refusing changed installed addition: ' + str(path))
    if not check:
        for path, content in writes.items():
            path.parent.mkdir(parents=True, exist_ok=True)
            if not path.exists() or path.read_bytes() != content:
                path.write_bytes(content)
    return writes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tree', type=Path)
    parser.add_argument('--check', action='store_true')
    parser.add_argument('--retained', action='store_true', help='also install the separate fixed retained-pool APIs')
    args = parser.parse_args()
    try:
        writes = install(args.tree, args.check, args.retained)
    except (OSError, ValueError) as exc:
        parser.exit(1, str(exc) + '\n')
    count = 'eight' if args.retained else 'five'
    print(('Checked' if args.check else 'Installed') + ' ' + count + ' owner RAM files in ' + str(args.tree))


if __name__ == '__main__':
    main()
