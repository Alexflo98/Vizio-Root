#!/usr/bin/env python3
"""Install owner IRQ additions into an explicitly supplied, pinned source tree.

No build, connection, boot, module insertion or device IO. Refuses source drift;
reruns accept only byte-identical installed files. Preserve a separate baseline.
"""
import argparse
import hashlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SOURCES = {
    'kernel/irq/resend.c': ('e5325e0b7fd7a3c996d793df3de88ed6e620f7203579a16afce25228afa7eb55', 'resend_owner.inc'),
    'drivers/irqchip/irq-gic.c': ('60dfd267e461edd07ec90d4b18d3240e63c1a96312e7a84d3eb6d49be55c49ec', 'gic_owner.inc'),
}

def install(tree, check=False):
    writes = {}
    for name, (expected, addition) in SOURCES.items():
        path = tree / name
        old = path.read_bytes()
        suffix = ('\n/* Owner audio IRQ drain additions; explicit callers only. */\n'
                  '#include "' + addition + '"\n').encode()
        original = old[:-len(suffix)] if old.endswith(suffix) else old
        if hashlib.sha256(original).hexdigest() != expected:
            raise SystemExit('Refusing source mismatch: ' + str(path))
        writes[path] = original + suffix
        writes[path.parent / addition] = (ROOT / addition).read_bytes()
    writes[tree / 'include/linux/owner_irq_drain.h'] = (ROOT / 'owner_irq_drain.h').read_bytes()
    for path, content in writes.items():
        if path.exists() and path.name not in ('resend.c', 'irq-gic.c') and path.read_bytes() != content:
            raise SystemExit('Refusing existing changed addition: ' + str(path))
    if not check:
        for path, content in writes.items():
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content)
    print(('Checked' if check else 'Installed') + ' five files in ' + str(tree))

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tree', type=Path)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    install(args.tree, args.check)
