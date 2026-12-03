"""Pinned-tree installer regression checks. Takes original of_reserved_mem.c."""
from pathlib import Path
import sys,tempfile
import install_ram as m


def main():
    if len(sys.argv) != 3:
        raise SystemExit('usage: test_install_ram.py /path/to/original/of_reserved_mem.c /path/to/original/drivers/of/Makefile')
    original = Path(sys.argv[1]).read_bytes()
    fixed = m.fix.patched(original)
    checks = 0
    with tempfile.TemporaryDirectory() as tmp:
        tree = Path(tmp)
        source = tree / m.fix.SOURCE
        source.parent.mkdir(parents=True)
        (source.parent/'Makefile').write_bytes(Path(sys.argv[2]).read_bytes())
        for initial in (original, fixed):
            source.write_bytes(initial)
            writes = m.install(tree, check=True)
            assert source.read_bytes() == initial
            m.install(tree)
            assert all(path.read_bytes() == content for path, content in writes.items())
            before = {p: p.read_bytes() for p in tree.rglob('*') if p.is_file()}
            m.install(tree); m.install(tree, check=True)
            assert all(p.read_bytes() == value for p, value in before.items())
            checks += 4
        for path in (source, source.parent/'Makefile', source.parent/'aproc_ram_owner.inc',
                     source.parent/'owner_aproc_ram_init.c', tree/'include/linux/owner_aproc_ram.h'):
            original_content = path.read_bytes()
            path.write_bytes(original_content + b'changed\n')
            before = {p: p.read_bytes() for p in tree.rglob('*') if p.is_file()}
            try:
                m.install(tree)
            except ValueError:
                pass
            else:
                raise AssertionError('accepted changed source/addition')
            assert all(p.read_bytes() == value for p, value in before.items())
            path.write_bytes(original_content)
            checks += 1
        for old, new in m.fix.REPLACEMENTS:
            source.write_bytes(original.replace(old, new))
            try:
                m.install(tree)
            except ValueError:
                pass
            else:
                raise AssertionError('accepted partial no-map fix')
            checks += 1
    print('PASS:', checks, 'owner RAM installer cases')


if __name__ == '__main__':
    main()
